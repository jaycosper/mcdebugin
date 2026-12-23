#!/usr/bin/env python3
"""Update console.kicad_pcb from the schematic netlist, keeping the placement (like the PCB
editor's "Update PCB from Schematic", but scriptable and with matching that survives renumbering).

The schematic generator renumbers references and reuses sheet UUIDs when parts are added or
removed (rev 0.4: STM32 -> RP2350B), so references and paths are unreliable keys. A board
footprint is matched to a schematic part by, in order:
  1. same sheet, footprint, value and pin -> net connections (unique for most parts);
  2. same sheet, footprint and value, in reference order (identical decoupling capacitors);
  3. same reference and footprint (the value changed).
Matched footprints keep their position and get the part's reference, value, fields, path and
nets. Board footprints without a part are deleted; parts without a footprint are loaded from the
library and parked at the board's top-left corner (place them afterwards). Tracks and vias stay;
DRC shows any that the new nets break.

Run with KiCad 10's Python, from console/hw, board closed in the GUI:
    K=<kicad>.AppImage
    $K kicad-cli sch export netlist --format kicadsexpr -o /tmp/console.net console.kicad_sch
    $K python3.11 tools/sync_pcb.py /tmp/console.net
(The AppImage's Python finds the stock footprints itself; elsewhere set KICAD_FOOTPRINT_DIR.)
"""
import os
import sys

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_pcb import read_netlist  # noqa: E402
from kisexpr import find, find1, parse  # noqa: E402

FP_DIR = os.environ.get('KICAD_FOOTPRINT_DIR') or (
    os.path.join(os.environ['KICAD_STOCK_DATA_HOME'], 'footprints')
    if 'KICAD_STOCK_DATA_HOME' in os.environ else None)  # set inside the AppImage
BOARD = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'console.kicad_pcb')


def sheet(path):
    return path.strip('/').split('/')[-1] if path != '/' else ''


def refkey(r):
    d = ''.join(ch for ch in r if ch.isdigit())
    return ''.join(ch for ch in r if not ch.isdigit()), int(d or 0)


def main():
    if not FP_DIR or len(sys.argv) != 2:
        sys.exit(__doc__)
    comps, pins = read_netlist(sys.argv[1])
    dnp = set()   # parts with the schematic's "do not populate" flag
    for c in find(find1(parse(open(sys.argv[1], encoding='utf-8').read()), 'components'), 'comp'):
        if any(find1(p, 'name')[1] == 'dnp' for p in find(c, 'property')):
            dnp.add(find1(c, 'ref')[1])
    board = pcbnew.LoadBoard(BOARD)

    def comp_sig(c):
        conn = frozenset((p, n) for (r, p), n in pins.items() if r == c['ref']
                         and not n.startswith('unconnected-'))
        return (sheet(c['sheet']), c['fp'], c['value'], conn)

    def fp_sig(f):
        conn = frozenset((p.GetNumber(), p.GetNetname()) for p in f.Pads()
                         if p.GetNetname() and not p.GetNetname().startswith('unconnected-'))
        return (f.GetSheetname(), f.GetFPID().GetUniStringLibId(), f.GetValue(), conn)

    free = sorted(board.GetFootprints(), key=lambda f: refkey(f.GetReference()))
    todo = sorted(comps, key=lambda c: refkey(c['ref']))
    match = {}
    for key_c, key_f in ((comp_sig, fp_sig),
                         (lambda c: comp_sig(c)[:3], lambda f: fp_sig(f)[:3]),
                         (lambda c: (c['ref'], c['fp']),
                          lambda f: (f.GetReference(), f.GetFPID().GetUniStringLibId()))):
        rest = []
        for c in todo:
            k = key_c(c)
            f = next((f for f in free if key_f(f) == k), None)
            if f is None:
                rest.append(c)
            else:
                match[c['ref']] = f
                free.remove(f)
        todo = rest

    nets = {n.GetNetname(): n for n in board.GetNetsByName().values()}
    for name in sorted(set(pins.values())):
        if name not in nets:
            ni = pcbnew.NETINFO_ITEM(board, name)
            board.Add(ni)
            nets[name] = ni

    for f in free:
        print(f'delete {f.GetReference()} {f.GetValue()}')
        board.Remove(f)
    for c in todo:
        lib, name = c['fp'].split(':')
        f = pcbnew.FootprintLoad(os.path.join(FP_DIR, lib + '.pretty'), name)
        if f is None:
            sys.exit(f'footprint {c["fp"]} not found')
        f.SetFPID(pcbnew.LIB_ID(lib, name))
        f.SetPosition(pcbnew.VECTOR2I(pcbnew.FromMM(25), pcbnew.FromMM(25)))
        board.Add(f)
        match[c['ref']] = f
        print(f'add {c["ref"]} {c["value"]} {c["fp"]}')

    renamed = 0
    for c in comps:
        f = match[c['ref']]
        if f.GetReference() != c['ref'] or f.GetValue() != c['value']:
            renamed += 1
        f.SetReference(c['ref'])
        f.SetValue(c['value'])
        f.SetPath(pcbnew.KIID_PATH(c['path']))
        for k, v in c['fields'].items():
            if k != 'Footprint':
                vis = f.GetField(k).IsVisible() if f.HasField(k) else False
                f.SetField(k, v)
                f.GetField(k).SetVisible(vis)
        f.SetDNP(c['ref'] in dnp)
        f.SetSheetname(sheet(c['sheet']))
        for pad in f.Pads():
            n = pins.get((c['ref'], pad.GetNumber()))
            if n:
                pad.SetNet(nets[n])
            else:
                pad.SetNetCode(0)
    board.BuildConnectivity()
    board.Save(BOARD)
    print(f'{len(comps)} parts: {len(todo)} added, {len(free)} deleted, '
          f'{renamed} renumbered or revalued')


if __name__ == '__main__':
    main()
