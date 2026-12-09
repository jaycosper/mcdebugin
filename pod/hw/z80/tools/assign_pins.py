#!/usr/bin/env python3
"""Chooses translator channels and FPGA balls for routing (pin swapping).

Run with KiCad's Python (pcbnew), from pod/hw/z80, on a placed board (place_pcb.py):

    $K python3.11 tools/assign_pins.py [z80-pod.kicad_pcb]

Inputs: the board (positions of the DIP plug, the '245 translators, the CLK translator, the FPGA
and the other parts), and tools/t20f169_pools.json, the FPGA's ball rules from the firmware's pin
planner (regenerate after changing make_peri.py's pools:
`efinix/make_peri.py --dump-pools <path>` in Efinity's Python).

1. Translator channels: within each '245 (its signals share DIR and OE_n), any channel may carry
   any of its signals. Pick the order with the shortest total B-pin to DIP-pin length. A minimum
   total-length matching has no crossing straight lines, which is what keeps the router happy.
2. FPGA balls: give each signal the ball with the shortest total ball-to-pin length (the A pin of
   its channel, the CLK translator, the translator DIR/OE_n pins, the LED and I2C parts), among the
   balls its category may use, with at most max_out outputs per bank-4 sub-bank (a Lagrangian
   penalty on the sub-bank's balls, raised until the budget holds).

Writes tools/xlat_channels.json and pod/fw/efinix/pin_plan_t20f169.json, then: gen_schematic.py,
netlist, place_pcb.py, fanout_bga.py, route. The firmware build (efinix/run.sh) reads the plan and
checks it again (make_peri.py, Interface Designer).
"""
import itertools
import json
import math
import os
import sys

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pod_pins import (CHANNEL_FILE, GROUPS, HERE, PLAN_FILE, PORT_NET,  # noqa: E402
                      load_channels)

POOLS = os.path.join(HERE, 't20f169_pools.json')
TOP = os.path.normpath(os.path.join(HERE, '..'))
# translator control nets -> (group, pad) of the '245 pins they drive
CTRL = {'XL_DIR_D': [('data', '1')], 'XL_OE_N_D': [('data', '19')],
        'XL_DIR_BUS': [(g, '1') for g in ('addr_lo', 'addr_hi', 'bus_ctl', 'ctl')],
        'XL_OE_N_BUS': [(g, '19') for g in ('addr_lo', 'addr_hi', 'bus_ctl')],
        'XL_OE_N_CTL': [('ctl', '19')]}


def short(net):
    return net.rsplit('/', 1)[-1]


def xy(p):
    v = p.GetPosition()
    return pcbnew.ToMM(v.x), pcbnew.ToMM(v.y)


def dist(a, b):
    return math.hypot(a[0] - b[0], a[1] - b[1])


def hungarian(cost):
    """Min-cost assignment, rows <= cols. Returns col index per row (O(n^2 m))."""
    n, m = len(cost), len(cost[0])
    INF = float('inf')
    u, v = [0.0] * (n + 1), [0.0] * (m + 1)
    p, way = [0] * (m + 1), [0] * (m + 1)
    for i in range(1, n + 1):
        p[0], j0 = i, 0
        minv, used = [INF] * (m + 1), [False] * (m + 1)
        while True:
            used[j0] = True
            i0, delta, j1 = p[j0], INF, 0
            for j in range(1, m + 1):
                if not used[j]:
                    cur = cost[i0 - 1][j - 1] - u[i0] - v[j]
                    if cur < minv[j]:
                        minv[j], way[j] = cur, j0
                    if minv[j] < delta:
                        delta, j1 = minv[j], j
            for j in range(m + 1):
                if used[j]:
                    u[p[j]] += delta
                    v[j] -= delta
                else:
                    minv[j] -= delta
            j0 = j1
            if p[j0] == 0:
                break
        while True:
            j1 = way[j0]
            p[j0] = p[j1]
            j0 = j1
            if j0 == 0:
                break
    res = [0] * n
    for j in range(1, m + 1):
        if p[j]:
            res[p[j] - 1] = j - 1
    return res


def main(path):
    board = pcbnew.LoadBoard(path)
    pools = json.load(open(POOLS))
    fps = {f.GetReference(): f for f in board.GetFootprints()}
    u7, j3 = fps['U7'], fps['J3']
    ballxy = {p.GetNumber(): xy(p) for p in u7.Pads()}
    dip = {short(p.GetNetname())[2:]: xy(p) for p in j3.Pads() if short(p.GetNetname()).startswith('T_')}

    # translators by the signals on their A pins (pads 2-9 = A1-A8)
    xl = {}
    for f in fps.values():
        if '245' not in f.GetValue():
            continue
        a_nets = {short(f.FindPadByNumber(str(k + 2)).GetNetname()) for k in range(8)}
        for g, sigs in GROUPS.items():
            if {s + '_F' for s in sigs} <= a_nets:
                xl[g] = f
    assert set(xl) == set(GROUPS), sorted(xl)

    # 1. channels
    old_ch = load_channels()
    channels, report = {}, []
    for g, sigs in GROUPS.items():
        f = xl[g]
        bpad = [xy(f.FindPadByNumber(str(18 - k))) for k in range(8)]   # B1..B8 = pads 18..11

        def length(order):
            return sum(dist(bpad[k], dip[s]) for k, s in enumerate(order) if s)
        best = min(itertools.permutations(sigs + [None] * (8 - len(sigs))), key=length)
        channels[g] = list(best)
        report.append(f'{f.GetReference()} {g}: B->DIP {length(old_ch[g]):.1f} -> {length(best):.1f} mm')

    # 2. balls: target point of every signal
    target = {}
    for g, order in channels.items():
        f = xl[g]
        for k, s in enumerate(order):
            if s:
                target[s + '_F'] = [xy(f.FindPadByNumber(str(k + 2)))]
    for net, pins in CTRL.items():
        target[net] = [xy(xl[g].FindPadByNumber(n)) for g, n in pins]
    for f in fps.values():
        if f is u7 or '245' in f.GetValue():
            continue
        for p in f.Pads():
            n = short(p.GetNetname())
            if n in ('CLK_F', 'LED_N', 'I2C_SCL', 'I2C_SDA'):
                target.setdefault(n, []).append(xy(p))

    ports = [p for p in pools['category'] if PORT_NET[p] in target]
    missing = set(pools['category']) - set(ports)
    assert not missing, f'no board position for {sorted(missing)}'
    balls = sorted({b for c in pools['eligible'].values() for b in c})
    elig = {c: set(v) for c, v in pools['eligible'].items()}
    outs = set(pools['output_categories'])
    sub = pools['subbank']

    def cost(port, b, lam):
        cat = pools['category'][port]
        if b not in elig[cat]:
            return 1e6
        pts = target[PORT_NET[port]]
        c = sum(dist(ballxy[b], q) for q in pts) / len(pts)
        if cat in outs and b in sub:
            c += lam[sub[b]]
        return c

    lam = {'4A': 0.0, '4B': 0.0}
    for _ in range(200):
        pick = hungarian([[cost(p, b, lam) for b in balls] for p in ports])
        plan = {p: balls[j] for p, j in zip(ports, pick)}
        over = {r: sum(1 for p, b in plan.items() if pools['category'][p] in outs and sub.get(b) == r)
                - pools['max_out'] for r in lam}
        if all(v <= 0 for v in over.values()):
            break
        for r, v in over.items():
            if v > 0:
                lam[r] += 0.25
    else:
        sys.exit('could not meet the bank-4 output budget')
    assert all(cost(p, b, {'4A': 0, '4B': 0}) < 1e6 for p, b in plan.items())

    def total(pl):
        return sum(cost(p, b, {'4A': 0, '4B': 0}) for p, b in pl.items())
    old = {p: b for p, b in pools['current'].items() if p in plan}
    report.append(f'FPGA ball -> pin (with the new channels): original plan {total(old):.0f} mm, '
                  f'new {total(plan):.0f} mm; {sum(old[p] != plan[p] for p in plan)} of '
                  f'{len(plan)} signals move')

    with open(CHANNEL_FILE, 'w') as f:
        json.dump(channels, f, indent=1)
        f.write('\n')
    with open(PLAN_FILE, 'w') as f:
        json.dump({'note': 'FPGA balls chosen for routing by pod/hw/z80/tools/assign_pins.py; '
                           'make_peri.py checks them against its pools.',
                   'balls': dict(sorted(plan.items()))}, f, indent=1)
        f.write('\n')
    print('\n'.join(report))
    print(f'wrote {CHANNEL_FILE}, {PLAN_FILE}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(TOP, 'z80-pod.kicad_pcb')))
