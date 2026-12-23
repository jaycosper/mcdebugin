#!/usr/bin/env python3
"""Bootstrap generator for the Z80 pod schematic (KiCad 10).

Writes z80-pod.kicad_sch (root) and its sub-sheets from the netlist below. Parts come from KiCad's
own libraries (embedded in the schematic, as KiCad does) and the FPGA symbol in
lib/snapmagic/ (import_fpga_sym.py).
Each pin gets a short wire and a net label (or a power symbol or a no-connect flag), so the sheets
are netlist-style: correct and ERC-checked, but not laid out for reading. Tidy them in the editor.

The sheet machinery (Sheet, part placement, labels, output) is copied from
console/hw/tools/gen_schematic.py; kisexpr.py is a copy of the handheld's.

Once the schematic has been edited in KiCad, the .kicad_sch files are the source, and this script
must not be rerun over them (it would discard the edits). It stays as a record of how the first
version was made.

    KICAD_SYMBOL_DIR=<kicad>/share/kicad/symbols python3 tools/gen_schematic.py
"""
import csv
import math
import os
import re
import sys
import uuid

from kisexpr import Q, SymbolLib, dump, find, find1
from pod_pins import C_SIGS, IN_SIGS, PORT_NET, load_channels, load_plan

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, '..'))
PROJECT = 'z80-pod'
NS = uuid.UUID('3b8e1f52-7c4d-4a90-b6e2-91d05c7a4f38')
G = 2.54
STUB = 2.54
POWER_NETS = {'GND', '+1V2', '+3V3', 'VBUS'}


def uid(key):
    return str(uuid.uuid5(NS, key))


ROOT_UUID = uid('root')


def snap(v):
    return round(v / 1.27) * 1.27


def font(justify=None, hide=False, size=1.27):
    e = ['effects', ['font', ['size', size, size]]]
    if justify:
        e.append(['justify'] + justify.split())
    if hide:
        e.append(['hide', 'yes'])
    return e


class Refs:
    def __init__(self):
        self.n = {}

    def next(self, prefix):
        self.n[prefix] = self.n.get(prefix, 0) + 1
        return f'{prefix}{self.n[prefix]}'


REFS = Refs()
PWR = Refs()


class Sheet:
    def __init__(self, name, file, page, paper, title, comments=()):
        self.name, self.file, self.page, self.paper = name, file, page, paper
        self.title, self.comments = title, comments
        self.block_uuid = uid('block:' + name)
        self.file_uuid = uid('file:' + name)
        self.path = f'/{ROOT_UUID}/{self.block_uuid}'
        self.items = []
        self.libsyms = {}
        self.labels = []  # (net, x, y, angle)
        self.k = 0

    def u(self):
        self.k += 1
        return uid(f'{self.name}:{self.k}')

    # ---- primitives ----
    def wire(self, x1, y1, x2, y2):
        self.items.append(['wire', ['pts', ['xy', x1, y1], ['xy', x2, y2]],
                           ['stroke', ['width', 0], ['type', 'default']], ['uuid', Q(self.u())]])

    def no_connect(self, x, y):
        self.items.append(['no_connect', ['at', x, y], ['uuid', Q(self.u())]])

    def text(self, s, x, y, size=1.27):
        self.items.append(['text', Q(s), ['exclude_from_sim', 'no'], ['at', x, y, 0],
                           font('left top', size=size), ['uuid', Q(self.u())]])

    def label(self, net, x, y, ang):
        self.labels.append((net, x, y, ang))

    def _libsym(self, lib, name):
        lib_id = f'{lib}:{name}'
        if lib_id not in self.libsyms:
            self.libsyms[lib_id] = LIBS.embed(lib, name)
        return lib_id

    def _instance(self, lib, name, x, y, rot, ref, value, fp, props, pins, in_bom=True,
                  ref_at=None, val_at=None, hide_ref=False, hide_val=False, dnp=False,
                  val_angle=0, unit=1):
        lib_id = self._libsym(lib, name)
        node = ['symbol', ['lib_id', Q(lib_id)], ['at', x, y, rot], ['unit', unit],
                ['exclude_from_sim', 'no'], ['in_bom', 'yes' if in_bom else 'no'],
                ['on_board', 'yes'], ['dnp', 'yes' if dnp else 'no'], ['uuid', Q(self.u())]]
        rx, ry, rj = ref_at
        vx, vy, vj = val_at
        node.append(['property', Q('Reference'), Q(ref), ['at', rx, ry, 0], font(rj, hide_ref)])
        node.append(['property', Q('Value'), Q(value), ['at', vx, vy, val_angle], font(vj, hide_val)])
        node.append(['property', Q('Footprint'), Q(fp or ''), ['at', x, y, 0], font(hide=True)])
        allp = {'Datasheet': '', 'Description': ''}
        allp.update(props)
        for k, v in allp.items():
            node.append(['property', Q(k), Q(v), ['at', x, y, 0], font(hide=True)])
        for p in pins:
            node.append(['pin', Q(p['num']), ['uuid', Q(self.u())]])
        node.append(['instances', ['project', Q(PROJECT),
                                   ['path', Q(self.path), ['reference', Q(ref)], ['unit', unit]]]])
        self.items.append(node)

    def power(self, net, x, y, outward):
        """Power symbol (or PWR_FLAG) whose pin is at (x, y), body pointing along `outward`."""
        body = 270 if net == 'GND' else 90
        rot = (outward - body) % 360
        sym = LIBS.get('power', net)
        flag = net == 'PWR_FLAG'
        ref = '#FLG' + PWR.next('F')[1:].zfill(2) if flag else '#PWR' + PWR.next('P')[1:].zfill(3)
        dx, dy = math.cos(math.radians(outward)), -math.sin(math.radians(outward))
        off = 6.35 if abs(dx) > 0.5 else 5.08
        vx, vy = snap(x + dx * off), snap(y + dy * off)
        just = None
        if abs(dx) > 0.5:
            just = 'left' if dx > 0 else 'right'
        self._instance('power', net, x, y, rot, ref, net, '', {}, sym['pins'], in_bom=False,
                       ref_at=(x, y, None), val_at=(vx, vy, just), hide_ref=True,
                       val_angle=90 if rot % 180 == 90 else 0)

    # ---- parts ----
    def part(self, lib, name, x, y, conns, value=None, fp=None, ref=None, props=None,
             default=None, rot=0, dnp=False, unit=1):
        """Place a part (one unit of it); conns maps pin number (or pin name) -> net, 'NC', or a
        power net."""
        x, y = snap(x), snap(y)
        sym = LIBS.get(lib, name)
        pins = [p for p in sym['pins'] if p['unit'] in (0, unit)]
        prefix = sym['props'].get('Reference', 'U')
        ref = ref or REFS.next(prefix)
        value = value or sym['props'].get('Value', name)
        fp = fp if fp is not None else sym['props'].get('Footprint', '')
        # group pins by position (stacked pins share one connection)
        groups = {}
        for p in pins:
            r = math.radians(rot)
            px = p['x'] * math.cos(r) - p['y'] * math.sin(r)
            py = p['x'] * math.sin(r) + p['y'] * math.cos(r)
            key = (round(x + px, 2), round(y - py, 2))
            groups.setdefault(key, []).append(p)
        used = set()
        xs, ys = [], []
        power_stubs = {}
        for (px, py), ps in groups.items():
            xs.append(px)
            ys.append(py)
            specs = set()
            for p in ps:
                for k in (p['num'], p['name']):
                    if k in conns:
                        specs.add(conns[k])
                        used.add(k)
            if not specs:
                if default is None:
                    raise SystemExit(f'{ref} {name}: pin {ps[0]["num"]} ({ps[0]["name"]}) unconnected')
                specs = {default}
            if len(specs) != 1:
                raise SystemExit(f'{ref}: stacked pins {[p["num"] for p in ps]} disagree: {specs}')
            net = specs.pop()
            vis = [p for p in ps if not p['hide']] or ps
            outward = (vis[0]['a'] + rot + 180) % 360
            if net in POWER_NETS:
                power_stubs.setdefault((net, outward), []).append((px, py))
            else:
                self.connect(net, px, py, outward)
        for (net, outward), pts in power_stubs.items():
            self.power_run(net, outward, pts)
        extra = set(conns) - used
        if extra:
            raise SystemExit(f'{ref} {name}: unknown pins {sorted(extra)}')
        # field placement
        two_pin_vertical = len(pins) == 2 and abs(pins[0]['x'] - pins[1]['x']) < 0.01 and rot == 0
        if two_pin_vertical:
            ref_at = (x + 2.54, y - 1.27, 'left')
            val_at = (x + 2.54, y + 1.27, 'left')
        else:
            body = body_box(sym, x, y, rot, unit) or (min(xs), min(ys), max(xs), max(ys))
            ref_at = (body[0], snap(body[1] - 1.27), 'left bottom')
            down = any((p['a'] + rot) % 360 == 90 for p in pins)  # pins on the bottom edge
            val_at = (body[0], snap(body[3] + (11.43 if down else 1.27)), 'left top')
        self._instance(lib, name, x, y, rot, ref, value, fp, props or {}, pins,
                       ref_at=ref_at, val_at=val_at, dnp=dnp, unit=unit)
        return ref

    def part_units(self, lib, name, places, conns, value=None, default=None):
        """Place every unit of a multi-unit part; places maps unit -> (x, y), conns as in part()."""
        sym = LIBS.get(lib, name)
        units = sorted({p['unit'] for p in sym['pins']} - {0})
        assert sorted(places) == units, (sorted(places), units)
        unknown = set(conns) - {k for p in sym['pins'] for k in (p['num'], p['name'])}
        if unknown:
            raise SystemExit(f'{name}: unknown pins {sorted(unknown)}')
        ref = None
        for u in units:
            keys = {k for p in sym['pins'] if p['unit'] == u for k in (p['num'], p['name'])}
            x, y = places[u]
            ref = self.part(lib, name, x, y, {k: v for k, v in conns.items() if k in keys},
                            value, ref=ref, default=default, unit=u)
        return ref

    def connect(self, net, px, py, outward):
        if net == 'NC':
            self.no_connect(px, py)
            return
        dx, dy = math.cos(math.radians(outward)), -math.sin(math.radians(outward))
        ex, ey = round(px + dx * STUB, 2), round(py + dy * STUB, 2)
        self.wire(px, py, ex, ey)
        if net in POWER_NETS or net == 'PWR_FLAG':
            self.power(net, ex, ey, outward)
        else:
            self.label(net, ex, ey, outward)

    def power_run(self, net, outward, pts):
        """Power pins on one edge: adjacent pins (2.54 apart) share one bar and one symbol."""
        horiz = outward in (0, 180)  # stubs run horizontally; pins stacked along y
        lines = {}
        for px, py in pts:
            lines.setdefault(px if horiz else py, []).append(py if horiz else px)
        dx, dy = round(math.cos(math.radians(outward))), -round(math.sin(math.radians(outward)))
        for line, coords in lines.items():
            coords.sort()
            runs = [[coords[0]]]
            for c in coords[1:]:
                if c - runs[-1][-1] <= G + 0.01:
                    runs[-1].append(c)
                else:
                    runs.append([c])
            for run in runs:
                if len(run) == 1:
                    px, py = (line, run[0]) if horiz else (run[0], line)
                    self.connect(net, px, py, outward)
                    continue
                ends = []
                for c in run:
                    px, py = (line, c) if horiz else (c, line)
                    ex, ey = round(px + dx * STUB, 2), round(py + dy * STUB, 2)
                    self.wire(px, py, ex, ey)
                    ends.append((ex, ey))
                for (x1, y1), (x2, y2) in zip(ends, ends[1:]):
                    self.wire(x1, y1, x2, y2)
                for ex, ey in ends[1:-1]:
                    self.items.append(['junction', ['at', ex, ey], ['diameter', 0],
                                       ['color', 0, 0, 0, 0], ['uuid', Q(self.u())]])
                # symbol on the first end, one more stub out
                ex, ey = ends[0]
                fx, fy = round(ex + dx * STUB, 2), round(ey + dy * STUB, 2)
                self.wire(ex, ey, fx, fy)
                self.items.append(['junction', ['at', ex, ey], ['diameter', 0],
                                   ['color', 0, 0, 0, 0], ['uuid', Q(self.u())]])
                self.power(net, fx, fy, outward)

    # passives: vertical, pin 1 on top
    def R(self, x, y, top, bottom, value, fp='Resistor_SMD:R_0603_1608Metric', **kw):
        return self.part('Device', 'R', x, y, {'1': top, '2': bottom}, value, fp, **kw)

    def C(self, x, y, top, bottom, value, fp='Capacitor_SMD:C_0603_1608Metric', **kw):
        return self.part('Device', 'C', x, y, {'1': top, '2': bottom}, value, fp, **kw)

    def flag(self, x, y, net):
        """PWR_FLAG on a net: a flag whose pin carries a label/power symbol below it."""
        x, y = snap(x), snap(y)
        sym = LIBS.get('power', 'PWR_FLAG')
        ref = '#FLG' + PWR.next('F')[1:].zfill(2)
        self._instance('power', 'PWR_FLAG', x, y, 0, ref, 'PWR_FLAG', '', {}, sym['pins'],
                       in_bom=False, ref_at=(x, y, None), val_at=(x, y - 5.08, None),
                       hide_ref=True)
        self.connect(net, x, y, 270)


def body_box(sym, x, y, rot, unit=1):
    """Bounding box (sheet coords) of the unit's rectangles, rot 0 only."""
    if rot:
        return None
    bx = []
    for node in find(sym['node'], 'symbol'):
        m = re.match(r'.*_(\d+)_\d+$', node[1])
        if m and int(m.group(1)) not in (0, unit):
            continue
        for r in find(node, 'rectangle'):
            s, e = find1(r, 'start'), find1(r, 'end')
            bx.append((float(s[1]), float(s[2]), float(e[1]), float(e[2])))
    if not bx:
        return None
    x0 = min(min(b[0], b[2]) for b in bx)
    x1 = max(max(b[0], b[2]) for b in bx)
    y0 = min(min(b[1], b[3]) for b in bx)
    y1 = max(max(b[1], b[3]) for b in bx)
    return (snap(x + x0), y - y1, snap(x + x1), y - y0)


DATE = '2026-12-07'


# ---------------------------------------------------------------------------------------------
# Netlist
# ---------------------------------------------------------------------------------------------

R04 = 'Resistor_SMD:R_0402_1005Metric'
C04 = 'Capacitor_SMD:C_0402_1005Metric'
C06 = 'Capacitor_SMD:C_0603_1608Metric'
RN = 'Resistor_SMD:R_Array_Convex_4x0402'


def r(s, x, y, top, bottom, value, **kw):
    return s.R(x, y, top, bottom, value, R04, **kw)


def c(s, x, y, top, bottom, value, fp=C04, **kw):
    return s.C(x, y, top, bottom, value, fp, **kw)


def rpack(s, x, y, pairs, value, **kw):
    """4-element array: pairs[k] = (net on pin k+1, net on pin 8-k); None = element unused."""
    conns = {}
    for k in range(4):
        a, b = pairs[k] if k < len(pairs) and pairs[k] else ('NC', 'NC')
        conns[str(k + 1)] = a
        conns[str(8 - k)] = b
    return s.part('Device', 'R_Pack04', x, y, conns, value, RN, **kw)


# Ball map: pod/fw/efinix/pins_t20f169.csv (generated by efinix/make_peri.py). The balls of the
# target signals, translator controls, LED and I2C come from the firmware's pin plan
# (pin_plan_t20f169.json, written by tools/assign_pins.py); without one, the original plan below.
A_BALLS = ['N2', 'N3', 'M1', 'M2', 'L3', 'M3', 'L4', 'K4', 'M5', 'N5', 'J12', 'H13', 'L13', 'M13',
           'K7', 'L7']
D_BALLS = ['M7', 'N7', 'K8', 'L8', 'N8', 'M8', 'L9', 'K9']
C_BALLS = ['N9', 'M9', 'L10', 'K10', 'J2', 'F1', 'G2', 'E1']
IN_BALLS = ['D1', 'D2', 'M10', 'N10', 'G13']

FPGA_PINS = {
    'E3': 'OSC_50M',
    # LVDS (bank 4, on-chip 100 R on the receivers)
    'J13': 'LINK_RX_P', 'K13': 'LINK_RX_N', 'N11': 'PROBE_P', 'N12': 'PROBE_N',
    'K6': 'LINK_TX_P', 'L6': 'LINK_TX_N', 'N6': 'LINK_TX2_P', 'M6': 'LINK_TX2_N',
    'F2': 'CLK_F',
    'H3': 'XL_DIR_D', 'G3': 'XL_OE_N_D', 'F3': 'XL_DIR_BUS', 'C1': 'XL_OE_N_BUS',
    'B1': 'XL_OE_N_CTL',
    'D13': 'LED_N', 'F12': 'I2C_SCL', 'E13': 'I2C_SDA',
    # configuration (x1 active SPI) and JTAG
    'L1': 'CFG_SS_N', 'K1': 'CFG_CCK', 'J1': 'CFG_MOSI', 'K3': 'CRESET_N', 'L2': 'CDONE',
    'H1': 'TCK', 'H2': 'TMS', 'J3': 'TDI', 'G1': 'TDO', 'H12': 'TEST_N', 'J11': 'CBUS0',
    'N4': 'REF_RES',
}
for i, b in enumerate(A_BALLS):
    FPGA_PINS[b] = f'A{i}_F'
for i, b in enumerate(D_BALLS):
    FPGA_PINS[b] = f'D{i}_F'
for n, b in zip(C_SIGS + IN_SIGS, C_BALLS + IN_BALLS):
    FPGA_PINS[b] = n + '_F'
_plan = load_plan()
if _plan:
    _moved = {PORT_NET[p] for p in _plan}
    FPGA_PINS = {b: n for b, n in FPGA_PINS.items() if n not in _moved}
    for _p, _b in _plan.items():
        assert _b not in FPGA_PINS, (_p, _b, FPGA_PINS.get(_b))
        FPGA_PINS[_b] = PORT_NET[_p]
# configuration balls that are also user I/O: CDI1 (J2) carries the flash's DO, CBUS1 (G13) needs
# its strap pull-up, whatever signal (if any) uses them after configuration
FPGA_PINS.setdefault('J2', 'CFG_MISO')
FPGA_PINS.setdefault('G13', 'CBUS1')
CHANNELS = load_channels()


def _on(ball):
    n = FPGA_PINS.get(ball)
    return ('/' + n[:-2].replace('_N', '') if n.endswith('_N_F') else n[:-2]) if n and n.endswith('_F') \
        else 'unused'


def fpga_sheet(s):
    s.text('FPGA: Efinix Trion T20F169I4 (pod/docs/pod-hardware.md, efinix/README.md)\n'
           'Symbol: SnapMagic T20F169C3, renamed (C3/C4/I3/I4 share one ball map).\n\n'
           'Balls follow pod/fw/efinix/pins_t20f169.csv. Unused balls carry no-connect flags.\n'
           'Supplies (T20 data sheet v6.0 tables 66, 69): VCC 1.2 V; VCCA_TL/TR/BR 1.2 V filtered (+1V2A);\n'
           'unused MIPI: VCC12A_MIPI_TX/RX and VCC25A_MIPI to VCC (1.2 V), MIPI signal balls open;\n'
           'all VCCIO 3.3 V (bank 4 is 3.3 V only). REF_RES: 12k 1% to GND (bank 4 LVDS TX in use).\n'
           'Configuration (AN006): x1 active SPI = SS_N, TEST_N, CBUS[2:0] high (CBUS2 not bonded on F169).\n'
           f'CDI0 = flash DI, CDI1 (J2) = flash DO. J2 is {_on("J2")} after configuration: the flash is\n'
           'deselected (SS_N pulled up) and its DO is Hi-Z then; that translator is off during\n'
           f'configuration (OE_n pull-up). CBUS1 (G13): {_on("G13")} after configuration (10k strap\n'
           f'pull-up). CBSEL0/1 (D2/D1): {_on("D2")} / {_on("D1")}.\n'
           'Target-signal balls: pod/fw/efinix/pin_plan_t20f169.json (tools/assign_pins.py).\n'
           'JTAG on a Tag-Connect TC2050 (ARM 10-pin layout; pin 10 = CRESET_N). The flash is programmed\n'
           'through the FPGA (Efinity SPI active via JTAG bridge).\n'
           'Second LVDS TX (N6/M6, TX08) for USB-C TX2: o_link_tx2, same data as K6/L6. The LVDS spacing\n'
           'rule then blocks TX06 (K5/L5).',
           G * 6, G * 6)
    by_pad = {'VCC': '+1V2', 'VCC12A_MIPI0_TX': '+1V2', 'VCC12A_MIPI0_RX': '+1V2',
                  'VCC12A_MIPI1_TX': '+1V2', 'VCC12A_MIPI1_RX': '+1V2', 'VCC25A_MIPI0': '+1V2',
                  'VCC25A_MIPI1': '+1V2', 'VCCA_TL': '+1V2A', 'VCCA_TR': '+1V2A',
              'VCCA_BR': '+1V2A', 'GND': 'GND', 'GNDA_MIPI': 'GND'}
    for p in ('VCCIO1A', 'VCCIO1B_1C_1D', 'VCCIO1E', 'VCCIO3A_3B', 'VCCIO3C_3D_3E', 'VCCIO4A',
              'VCCIO4B'):
        by_pad[p] = '+3V3'
    # SnapMagic numbers repeated supply pins (GND_1__3), so connect supplies by ball
    conns = dict(FPGA_PINS)
    with open(os.path.join(OUT, 'lib', 'T20F169_balls.csv')) as f:
        for b in csv.DictReader(f):
            if b['pad'] in by_pad:
                conns[b['ball']] = by_pad[b['pad']]
    # units: 1 supplies, 2/3/4 bank 1 (4 = configuration, JTAG), 5/9 bank 3, 6/10 bank 4 (LVDS),
    # 7/8 MIPI (unused)
    s.part_units('snapmagic', 'T20F169I4', {
        1: (G * 95, G * 45), 4: (G * 95, G * 100), 2: (G * 95, G * 125), 3: (G * 95, G * 150),
        10: (G * 150, G * 30), 6: (G * 150, G * 62), 5: (G * 150, G * 92), 9: (G * 150, G * 117),
        7: (G * 205, G * 30), 8: (G * 205, G * 65)}, conns, 'T20F169I4', default='NC')
    # configuration pull-ups (AN006: 10k), TEST_N, CBUS
    y = G * 52
    pulls = ['CRESET_N', 'CDONE', 'CFG_SS_N', 'TEST_N', 'CBUS0', FPGA_PINS['G13'], 'TCK', 'TMS',
             'TDI', 'TDO']
    for i, net in enumerate(pulls):
        r(s, G * (8 + 5 * i), y, '+3V3', net, '10k')
    s.text(f'10k pull-ups: CRESET_N, CDONE, SS_N, TEST_N, CBUS0, CBUS1 (= {FPGA_PINS["G13"]}), JTAG.',
           G * 8, y + G * 6)
    # flash
    y = G * 78
    s.part('Memory_Flash', 'W25Q32JVZP', G * 22, y,
           {'1': 'CFG_SS_N', '2': FPGA_PINS['J2'], '3': 'FL_WP_N', '4': 'GND', '5': 'CFG_MOSI',
            '6': 'CFG_CCK', '7': 'FL_HOLD_N', '8': '+3V3', '9': 'GND'}, 'W25Q16JVUXIQ',
           'Package_SON:Winbond_USON-8-1EP_3x2mm_P0.5mm_EP0.2x1.6mm',
           props={'Description': '16 Mbit SPI NOR (T20 bitstream ~5 Mbit)'})
    c(s, G * 40, y, '+3V3', 'GND', '100n')
    r(s, G * 45, y, '+3V3', 'FL_WP_N', '10k')
    r(s, G * 50, y, '+3V3', 'FL_HOLD_N', '10k')
    # JTAG
    y = G * 106
    s.part('Connector', 'Conn_ARM_JTAG_SWD_10', G * 22, y,
           {'1': '+3V3', '2': 'TMS', '4': 'TCK', '6': 'TDO', '8': 'TDI', '7': 'NC', '3': 'GND',
            '5': 'GND', '9': 'GND', '10': 'CRESET_N'}, 'JTAG (TC2050)',
           'Connector:Tag-Connect_TC2050-IDC-NL_2x05_P1.27mm_Vertical',
           props={'Description': 'Footprint only (Tag-Connect cable), no part'})
    # oscillator
    y = G * 132
    s.part('Oscillator', 'SiT8008xx-1x-xxE', G * 22, y,
           {'1': '+3V3', '2': 'GND', '3': 'OSC_50M', '4': '+3V3'}, '50MHz 3.3V',
           'Oscillator:Oscillator_SMD_SiT_PQFN-4Pin_2.0x1.6mm',
           props={'MPN': 'SiT8008BI-12-33E-50.000000', 'Description': '50 MHz CMOS oscillator'})
    c(s, G * 36, y, '+3V3', 'GND', '100n')
    # REF_RES, LED
    r(s, G * 50, G * 132, 'REF_RES', 'GND', '12k 1%')
    r(s, G * 50, G * 150, '+3V3', 'LED_A', '1k')
    s.part('Device', 'LED', G * 58, G * 156, {'2': 'LED_A', '1': 'LED_N'}, 'green',
           'LED_SMD:LED_0402_1005Metric')


def power_sheet(s):
    s.text('Pod power, from the cable (VBUS 5 V, switched and current-limited by the handheld)\n\n'
           'T20 power-up order (data sheet v6.0, fig. 28): VCC and VCCA first, then VCCIO; MIPI supplies\n'
           'are tied to VCC (unused). So +1V2 starts from VBUS and +3V3 is enabled by +1V2\n'
           '(TLV757P EN: VHI 1 V min). Ramp 10 V/ms max: TLV757P soft start ~0.5 ms.\n'
           'CRESET_N: TPS3808G33 (3.07 V, open drain, CT 33 nF = 190 ms) holds the FPGA in reset until\n'
           '+3V3 is stable; the JTAG connector (pin 10) can also pull CRESET_N low (R4 1k, R5 pull-up).\n'
           '/MR (SUP_MR_N, FPGA J12, 10k pull-up): the updater pulls it for FW_BOOT, a full CRESET that\n'
           'also clears the Trion lock after a fallback (fw-update.md 5.4). The FPGA has weak pull-ups\n'
           'while blank or configuring, and the application leaves J12 unassigned.\n'
           'Budget (open): 1.2 V LDO drops 3.8 V; at 80 mA that is 0.3 W in WSON-6 2x2 (~70 C/W\n'
           'with thermal pad on a 4-layer board). Check with the Efinity power estimator; buck if needed.\n'
           'Decoupling: one 100 nF per supply ball pair + bulk; place at the BGA.',
           G * 6, G * 6)
    y = G * 40
    s.part('Regulator_Linear', 'TLV75712PDRV', G * 20, y,
           {'6': 'VBUS', '4': 'VBUS', '1': '+1V2', '3': 'GND', '7': 'GND', '2': 'NC', '5': 'NC'})
    c(s, G * 10, y + G * 8, 'VBUS', 'GND', '1u')
    c(s, G * 30, y + G * 8, '+1V2', 'GND', '1u')
    s.part('Regulator_Linear', 'TLV75733PDRV', G * 52, y,
           {'6': 'VBUS', '4': '+1V2', '1': '+3V3', '3': 'GND', '7': 'GND', '2': 'NC', '5': 'NC'})
    c(s, G * 42, y + G * 8, 'VBUS', 'GND', '1u')
    c(s, G * 62, y + G * 8, '+3V3', 'GND', '1u')
    s.flag(G * 72, y - G * 6, 'GND')
    # supervisor
    s.part('Power_Supervisor', 'TPS3808DBV', G * 90, y,
           {'6': '+3V3', '5': '+3V3', '2': 'GND', '1': 'SUP_RST_N', '3': 'SUP_MR_N', '4': 'SUP_CT'},
           'TPS3808G33DBVR', props={'MPN': 'TPS3808G33DBVR', 'LCSC': 'C43698'})
    r(s, G * 104, y, 'SUP_RST_N', 'CRESET_N', '1k')
    # new parts numbered after the existing ones, so no reference changes on the board
    c(s, G * 84, y + G * 10, 'SUP_CT', 'GND', '33n', ref='C50')
    c(s, G * 96, y + G * 10, '+3V3', 'GND', '100n', ref='C51')
    r(s, G * 110, y + G * 10, '+3V3', 'SUP_MR_N', '10k', ref='R31')
    # VCCA filter
    y = G * 66
    s.part('Device', 'FerriteBead_Small', G * 12, y, {'1': '+1V2', '2': '+1V2A'}, '600R@100MHz',
           'Inductor_SMD:L_0402_1005Metric')
    c(s, G * 20, y, '+1V2A', 'GND', '4.7u', C06)
    for i in range(3):
        c(s, G * (25 + 5 * i), y, '+1V2A', 'GND', '100n')
    s.flag(G * 44, y - G * 4, '+1V2A')
    s.text('VCCA_TL, VCCA_TR, VCCA_BR: one 100 nF each.', G * 20, y + G * 6)
    # +1V2 and +3V3 decoupling
    y = G * 84
    c(s, G * 10, y, '+1V2', 'GND', '10u', C06)
    for i in range(10):
        c(s, G * (15 + 5 * i), y, '+1V2', 'GND', '100n')
    s.text('+1V2: VCC x8 (E4 F7 F9 G5 G8 G9 H6 J6) and the six MIPI supply balls (C3 E6 E7 E8 E9 E10).',
           G * 10, y + G * 6)
    y = G * 104
    c(s, G * 10, y, '+3V3', 'GND', '10u', C06)
    for i in range(10):
        c(s, G * (15 + 5 * i), y, '+3V3', 'GND', '100n')
    s.text('+3V3: VCCIO 1A 1BCD 1E 3AB 3CDE, 4A x4, 4B x2.', G * 10, y + G * 6)


def cable_sheet(s):
    s.text('Cable: USB-C (pod-hardware.md decision 10 option; matches console/hw rev 0.1)\n\n'
           'Handheld -> pod link on D+/D- (both rows): FPGA LVDS RX J13/K13, on-chip 100 R.\n'
           'Probe level (handheld drives TX1 and TX2) arrives on RX1 whichever way the plug is turned:\n'
           'FPGA LVDS RX N11/N12, on-chip 100 R. RX2 carries the same probe signal: 100 R across it.\n'
           'Pod -> handheld link: FPGA drives TX1 (K6/L6) and TX2 (N6/M6) with the same data, so the\n'
           'handheld (listening on its RX1) gets it with the plug either way round.\n'
           'CC1/CC2: Rd 5.1k to GND (the handheld turns VBUS on when it sees Rd). SBU unused, no VCONN.\n'
           'ESD: TPD4E05U06 (0.5 pF) on the ten high-speed lines and CC1/CC2.',
           G * 6, G * 6)
    y = G * 50
    s.part('Connector', 'USB_C_Receptacle', G * 16, y,
           {'GND': 'GND', 'SH': 'GND', 'VBUS': 'VBUS', 'CC1': 'CC1', 'CC2': 'CC2',
            'A6': 'LINK_RX_P', 'B6': 'LINK_RX_P', 'A7': 'LINK_RX_N', 'B7': 'LINK_RX_N',
            'SBU1': 'NC', 'SBU2': 'NC',
            'RX1+': 'PROBE_P', 'RX1-': 'PROBE_N', 'RX2+': 'RX2_P', 'RX2-': 'RX2_N',
            'TX1+': 'LINK_TX_P', 'TX1-': 'LINK_TX_N', 'TX2+': 'LINK_TX2_P', 'TX2-': 'LINK_TX2_N'},
           'USB-C (full-featured)', 'Connector_USB:USB_C_Receptacle_Amphenol_12401610E4-2A')
    r(s, G * 50, y - G * 10, 'CC1', 'GND', '5.1k', props={'Description': 'Rd, 1%'})
    r(s, G * 56, y - G * 10, 'CC2', 'GND', '5.1k', props={'Description': 'Rd, 1%'})
    r(s, G * 62, y - G * 10, 'RX2_P', 'RX2_N', '100')
    c(s, G * 70, y - G * 10, 'VBUS', 'GND', '10u', C06)
    c(s, G * 75, y - G * 10, 'VBUS', 'GND', '100n')
    s.flag(G * 82, y - G * 16, 'VBUS')
    y = G * 84
    for i, (a, b, cc, d) in enumerate((
            ('LINK_RX_P', 'LINK_RX_N', 'PROBE_P', 'PROBE_N'),
            ('LINK_TX_P', 'LINK_TX_N', 'LINK_TX2_P', 'LINK_TX2_N'),
            ('RX2_P', 'RX2_N', 'CC1', 'CC2'))):
        s.part('Power_Protection', 'TPD4E05U06DQA', G * (54 + 30 * i), y,
               {'1': a, '2': b, '4': cc, '5': d, '3': 'GND', '8': 'GND', '6': 'NC', '7': 'NC',
                '9': 'NC', '10': 'NC'})


# Z80 DIP-40
DIP = {1: 'A11', 2: 'A12', 3: 'A13', 4: 'A14', 5: 'A15', 6: 'CLK', 7: 'D4', 8: 'D3', 9: 'D5',
       10: 'D6', 12: 'D2', 13: 'D7', 14: 'D0', 15: 'D1', 16: 'INT_N', 17: 'NMI_N', 18: 'HALT_N',
       19: 'MREQ_N', 20: 'IORQ_N', 21: 'RD_N', 22: 'WR_N', 23: 'BUSACK_N', 24: 'WAIT_N',
       25: 'BUSREQ_N', 26: 'RESET_N', 27: 'M1_N', 28: 'RFSH_N'}
for _i in range(11):
    DIP[30 + _i] = f'A{_i}'


def xlat(s, x, y, dirnet, oenet, group, **kw):
    """SN74LVCR2245A (26 R series on every output): A side = FPGA (<sig>_F), B side = the DIP pin
    (T_<sig>). Channel order from tools/xlat_channels.json; spare channels A and B to GND."""
    conns = {'1': dirnet, '19': oenet, '10': 'GND', '20': 'VXL'}
    for k, sig in enumerate(CHANNELS[group]):
        conns[f'A{k}'] = sig + '_F' if sig else 'XL_SPARE'
        conns[f'B{k}'] = 'T_' + sig if sig else 'XL_SPARE'
    return s.part('74xx', '74HC245', x, y, conns, 'SN74LVCR2245ARGYR',
                  'Package_DFN_QFN:Texas_RGY_R-PVQFN-N20_EP2.05x3.05mm', **kw)


def target_sheet(s):
    s.text('Target: Z80 DIP-40 plug, level translators (pod-hardware.md)\n\n'
           'Translators: SN74LVCR2245A on VXL (3.3 V regulated from the target +5 V), so with the target\n'
           'off they are unpowered and Hi-Z (Ioff). Every output has an equivalent 26 R series resistor\n'
           '(no external series R). A side = FPGA, B side = target. DIR 1 = A->B (pod drives).\n'
           'Channel order per translator: tools/xlat_channels.json (chosen for routing).\n'
           'Groups: data (DIR, OE_n turn around per write); bus A0-A15 + /MREQ /IORQ /RD /WR (one OE_n,\n'
           'floats on a bus grant); control /M1 /RFSH /HALT /BUSACK (own OE_n, shares the bus DIR);\n'
           'CPU inputs /WAIT /INT /NMI /BUSREQ /RESET (DIR tied to B->A, OE_n from the expander P0).\n'
           'Unused channels: A and B to GND. OE_n pull-ups 10k to VXL keep the translators off until\n'
           'the FPGA (or expander) drives them.\n'
           'CLK: SN74LVC1T45, A 3.3 V, B target +5 V (full swing for driving CLK later); DIR from expander\n'
           'P1, 10k pull-down = read; 33 R series on CLK. Pull-ups to target +5 V:\n'
           '10k on D0-D7 (empty-bus reads give 0xFF), 47k on the CPU inputs.\n'
           '/RESET driver: 74LVC1G07 open drain (non-inverting), input from expander P2 with a 10k\n'
           'pull-up: P2 low pulls /RESET low. VXL bleeder 1k: the LDO cannot sink the current that\n'
           'target-side pull-ups push back through the translators.',
           G * 6, G * 6)
    # DIP plug: T_<sig> nets
    conns = {str(n): 'T_' + sig for n, sig in DIP.items()}
    conns['11'] = 'TGT_5V'
    conns['29'] = 'GND'
    s.part('Connector_Generic', 'Conn_02x20_Counter_Clockwise', G * 20, G * 110, conns,
           'Z80 DIP-40 plug', 'pod:Z80_Plug_DIP-40_W15.24mm',
           props={'Description': '2 x 20 machined-pin male strips, rows 15.24 mm apart'})
    s.flag(G * 12, G * 150, 'TGT_5V')
    # translators
    y = G * 52
    xlat(s, G * 55, y, 'XL_DIR_D', 'XL_OE_N_D', 'data')
    xlat(s, G * 80, y, 'XL_DIR_BUS', 'XL_OE_N_BUS', 'addr_lo')
    xlat(s, G * 105, y, 'XL_DIR_BUS', 'XL_OE_N_BUS', 'addr_hi')
    xlat(s, G * 130, y, 'XL_DIR_BUS', 'XL_OE_N_BUS', 'bus_ctl')
    xlat(s, G * 155, y, 'XL_DIR_BUS', 'XL_OE_N_CTL', 'ctl')
    # CPU inputs: B -> A (DIR low)
    xlat(s, G * 180, y, 'GND', 'CIN_OE_N', 'cpu_in')
    # spare translator channels: A and B to GND through a net tie (copper only), so ERC sees
    # passive pins on the tristate outputs instead of a power symbol
    s.part('Device', 'NetTie_2', G * 195, y - G * 22, {'1': 'XL_SPARE', '2': 'GND'}, 'NetTie',
           'NetTie:NetTie-2_SMD_Pad0.5mm')
    for i, net in enumerate(('XL_OE_N_D', 'XL_OE_N_BUS', 'XL_OE_N_CTL', 'CIN_OE_N')):
        r(s, G * (195 + 5 * i), y - G * 10, 'VXL', net, '10k')
    for i in range(6):
        c(s, G * (195 + 5 * i), y + G * 8, 'VXL', 'GND', '100n')
    # CLK translator
    y = G * 84
    s.part('Logic_LevelTranslator', 'SN74LVC1T45DBV', G * 200, y,
           {'VCCA': '+3V3', 'VCCB': 'TGT_5V', 'A': 'CLK_F', 'B': 'X_CLK', 'DIR': 'CLK_DIR',
            'GND': 'GND'}, 'SN74LVC1T45DCKR', 'Package_TO_SOT_SMD:SOT-363_SC-70-6')
    r(s, G * 212, y + G * 4, 'CLK_DIR', 'GND', '10k')
    c(s, G * 218, y + G * 4, '+3V3', 'GND', '100n')
    c(s, G * 223, y + G * 4, 'TGT_5V', 'GND', '100n')
    # CLK series resistor (the 1T45 has none built in; the '2245s do)
    r(s, G * 229, y + G * 4, 'X_CLK', 'T_CLK', '33')
    # pull-ups to the target +5 V
    y = G * 112
    rpack(s, G * 55, y, [('TGT_5V', f'T_D{i}') for i in range(4)], '10k')
    rpack(s, G * 68, y, [('TGT_5V', f'T_D{i}') for i in range(4, 8)], '10k')
    rpack(s, G * 81, y, [('TGT_5V', 'T_' + n) for n in IN_SIGS[:4]], '47k')
    rpack(s, G * 94, y, [('TGT_5V', 'T_' + IN_SIGS[4])], '47k')
    # VXL
    y = G * 140
    s.part('Regulator_Linear', 'TLV70033_SOT23-5', G * 70, y,
           {'IN': 'TGT_5V', 'EN': 'TGT_5V', 'OUT': 'VXL', 'GND': 'GND', 'NC': 'NC'},
           'TLV70033DDCR')
    c(s, G * 58, y + G * 8, 'TGT_5V', 'GND', '1u')
    c(s, G * 63, y + G * 8, 'TGT_5V', 'GND', '10u', C06)
    c(s, G * 82, y + G * 8, 'VXL', 'GND', '1u')
    r(s, G * 88, y + G * 8, 'VXL', 'GND', '1k', props={'Description': 'VXL bleeder'})
    # /RESET driver
    s.part('74xGxx', '74LVC1G07', G * 130, y, {'1': 'NC', '2': 'TRST_DRV', '3': 'GND',
                                              '4': 'T_RESET_N', '5': '+3V3'},
           'SN74LVC1G07DCKR', 'Package_TO_SOT_SMD:SOT-353_SC-70-5')
    r(s, G * 118, y - G * 4, '+3V3', 'TRST_DRV', '10k')
    c(s, G * 142, y + G * 4, '+3V3', 'GND', '100n')


def hk_sheet(s):
    s.text('Housekeeping on I2C (modules/pod_hk): TCA6408A expander (0x20) and ADS1015 ADC (0x48)\n\n'
           'Expander: P0 = U6 OE_n (CPU-input translator), P1 = CLK translator DIR, P2 = /RESET driver\n'
           'input, P3-P7 spare. Its pins are inputs after reset; the board pull resistors (target sheet)\n'
           'give the safe state. RESET_N from CDONE: held in reset until the FPGA is configured.\n'
           'ADC: target +5 V through 20k/10k (5.5 V -> 1.83 V), +-2.048 V range, 1 mV/code at the pin,\n'
           '3 mV at the target. 10 nF at AIN0. tgt_power: 16-sample average, on >= 4.5 V for 10 ms,\n'
           'off < 4.25 V. AIN1-3 unused (to GND); could monitor pod rails later.',
           G * 6, G * 6)
    y = G * 40
    s.part('Interface_Expansion', 'TCA6408ARGT', G * 24, y,
           {'~{RESET}': 'CDONE', 'P0': 'CIN_OE_N', 'P1': 'CLK_DIR', 'P2': 'TRST_DRV', 'P3': 'NC',
            'P4': 'NC', 'P5': 'NC', 'P6': 'NC', 'P7': 'NC', '~{INT}': 'NC', 'SCL': 'I2C_SCL',
            'SDA': 'I2C_SDA', 'V_{CCP}': '+3V3', 'V_{CCI}': '+3V3', 'ADDR': 'GND', 'GND': 'GND',
            'EPAD': 'GND'}, 'TCA6408ARGTR')
    c(s, G * 44, y, '+3V3', 'GND', '100n')
    s.part('Analog_ADC', 'ADS1015IDGS', G * 80, y,
           {'ADDR': 'GND', 'ALERT/RDY': 'NC', 'GND': 'GND', 'AIN0': 'TGT_5V_SNS', 'AIN1': 'GND',
            'AIN2': 'GND', 'AIN3': 'GND', 'VDD': '+3V3', 'SDA': 'I2C_SDA', 'SCL': 'I2C_SCL'},
           'ADS1015IDGSR')
    c(s, G * 98, y, '+3V3', 'GND', '100n')
    y = G * 70
    r(s, G * 60, y, 'TGT_5V', 'TGT_5V_SNS', '20k 1%')
    r(s, G * 66, y, 'TGT_5V_SNS', 'GND', '10k 1%')
    c(s, G * 72, y, 'TGT_5V_SNS', 'GND', '10n')
    r(s, G * 84, y, '+3V3', 'I2C_SCL', '4.7k')
    r(s, G * 90, y, '+3V3', 'I2C_SDA', '4.7k')


def emit_labels(s, global_nets):
    for net, x, y, ang in s.labels:
        just = 'right' if ang in (180, 270) else 'left'
        if net in global_nets:
            s.items.append(['global_label', Q(net), ['shape', 'passive'], ['at', x, y, ang],
                            ['fields_autoplaced', 'yes'], font(just), ['uuid', Q(s.u())],
                            ['property', Q('Intersheetrefs'), Q('${INTERSHEET_REFS}'),
                             ['at', x, y, 0], font(just, hide=True)]])
        else:
            s.items.append(['label', Q(net), ['at', x, y, ang], font(just + ' bottom'),
                            ['uuid', Q(s.u())]])


def title_block(title, page_comments):
    tb = ['title_block', ['title', Q(title)], ['date', Q(DATE)], ['rev', Q('0.1')],
          ['company', Q('McDebugin')]]
    for i, c in enumerate(page_comments, 1):
        tb.append(['comment', i, Q(c)])
    return tb


def write_sheet(s, extra=()):
    node = ['kicad_sch', ['version', 20250114], ['generator', Q('eeschema')],
            ['generator_version', Q('10.0')], ['uuid', Q(s.file_uuid)], ['paper', Q(s.paper)],
            title_block(s.title, s.comments), ['lib_symbols'] + list(s.libsyms.values())]
    node += s.items
    node += list(extra)
    node.append(['embedded_fonts', 'no'])
    with open(os.path.join(OUT, s.file), 'w') as f:
        f.write(dump(node) + '\n')


def main():
    global LIBS
    symdir = os.environ.get('KICAD_SYMBOL_DIR')
    if not symdir:
        sys.exit('set KICAD_SYMBOL_DIR to KiCad 10 share/kicad/symbols')
    libs = {n[:-len('.kicad_symdir')]: os.path.join(symdir, n) for n in os.listdir(symdir)
            if n.endswith('.kicad_symdir')}
    libs['snapmagic'] = os.path.join(OUT, 'lib', 'snapmagic', 'T20F169I4.kicad_sym')
    if not os.path.exists(libs['snapmagic']):
        sys.exit('lib/snapmagic/T20F169I4.kicad_sym missing: see tools/import_fpga_sym.py')
    LIBS = SymbolLib(libs)

    sheets = [
        Sheet('Cable', 'cable.kicad_sch', 2, 'A3', 'Z80 pod: cable (USB-C)'),
        Sheet('Power', 'power.kicad_sch', 3, 'A3', 'Z80 pod: power'),
        Sheet('FPGA', 'fpga.kicad_sch', 4, 'A2', 'Z80 pod: FPGA, configuration, clock'),
        Sheet('Target', 'target.kicad_sch', 5, 'A2', 'Z80 pod: target plug and translators'),
        Sheet('Housekeeping', 'housekeeping.kicad_sch', 6, 'A3',
              'Z80 pod: I2C expander and target voltage ADC'),
    ]
    for s, fn in zip(sheets, (cable_sheet, power_sheet, fpga_sheet, target_sheet, hk_sheet)):
        fn(s)
    seen = {}
    for s in sheets:
        for net, *_ in s.labels:
            seen.setdefault(net, set()).add(s.name)
    global_nets = {n for n, ss in seen.items() if len(ss) > 1}
    lonely = sorted(n for s in sheets for n in {l[0] for l in s.labels}
                    if sum(1 for l in s.labels if l[0] == n) == 1 and n not in global_nets)
    if lonely:
        sys.exit('nets with a single connection: ' + ' '.join(lonely))
    for s in sheets:
        emit_labels(s, global_nets)
        write_sheet(s)

    root = Sheet('root', 'z80-pod.kicad_sch', 1, 'A4', 'McDebugin Z80 pod')
    root.file_uuid = ROOT_UUID
    root.text('McDebugin Z80 pod, rev 0.1 (draft, ' + DATE + ')\n\n'
              'Plugs into the target\'s Z80 socket (DIP-40). Efinix Trion T20F169I4 FPGA, SN74LVCR2245A\n'
              'translators powered from the target, USB-C cable to the handheld.\n'
              'Design notes: pod/docs/pod-hardware.md. Generated by tools/gen_schematic.py;\n'
              'edit in KiCad from here on. Notes: README.md.',
              G * 6, G * 6)
    blocks = []
    for i, s in enumerate(sheets):
        x, y, w, h = G * (6 + 22 * i), G * 30, G * 18, G * 14
        blocks.append(['sheet', ['at', x, y], ['size', w, h], ['exclude_from_sim', 'no'],
                       ['in_bom', 'yes'], ['on_board', 'yes'], ['dnp', 'no'],
                       ['fields_autoplaced', 'yes'],
                       ['stroke', ['width', 0.1524], ['type', 'solid']],
                       ['fill', ['color', 0, 0, 0, 0.0]], ['uuid', Q(s.block_uuid)],
                       ['property', Q('Sheetname'), Q(s.name), ['at', x, y - 0.7116, 0],
                        font('left bottom')],
                       ['property', Q('Sheetfile'), Q(s.file), ['at', x, y + h + 0.5846, 0],
                        font('left top')],
                       ['instances', ['project', Q(PROJECT),
                                      ['path', Q('/' + ROOT_UUID), ['page', Q(str(s.page))]]]]])
    write_sheet(root, blocks + [['sheet_instances', ['path', Q('/'), ['page', Q('1')]]]])
    print('nets on several sheets:', ' '.join(sorted(global_nets)))


if __name__ == '__main__':
    main()
