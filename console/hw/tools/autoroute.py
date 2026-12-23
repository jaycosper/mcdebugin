#!/usr/bin/env python3
"""Autoroute console.kicad_pcb with Freerouting (Specctra DSN out, SES back in).

    $K python3.11 tools/autoroute.py export <out.dsn>     # board -> DSN
    <freerouting> -de <out.dsn> -do <out.ses> -mp 40       # route (outside KiCad)
    $K python3.11 tools/autoroute.py import <out.ses>     # SES -> board, zones refilled

Before the export, the inner layers are set to power planes (In1 = GND, In2 = +3V3, zones from
gen_pcb.py), so the router connects GND and +3V3 pads through vias into them and routes signals
on F.Cu and B.Cu only. Track widths come from the net classes in console.kicad_pro (Default
0.2 mm, Power 0.6 mm for the 5 V input and +5V, Vbus 0.3 mm for VBUS_POD: the USB-C pads
are 0.3 mm wide, and 0.3 mm of 1 oz outer copper carries the 1 A limit with about 10 C rise). The import replaces all existing
tracks and vias. Board closed in the GUI.

Freerouting 2.x keeps its settings in ~/.config/freerouting/freerouting.json; run it with
telemetry and analytics off there (profile.allow_telemetry, usage_and_diagnostic_data).
"""
import os
import sys

import pcbnew

BOARD = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'console.kicad_pcb')


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ('export', 'import'):
        sys.exit(__doc__)
    board = pcbnew.LoadBoard(BOARD)
    if sys.argv[1] == 'export':
        for layer in (pcbnew.In1_Cu, pcbnew.In2_Cu):
            board.SetLayerType(layer, pcbnew.LT_POWER)
        board.Save(BOARD)
        board = pcbnew.LoadBoard(BOARD)
        if not pcbnew.ExportSpecctraDSN(board, sys.argv[2]):
            sys.exit('DSN export failed')
        print(f'exported {sys.argv[2]}')
    else:
        # the SES import replaces all tracks and vias itself (removing them from Python first
        # crashes KiCad 10.0.7's binding)
        if not pcbnew.ImportSpecctraSES(board, sys.argv[2]):
            sys.exit('SES import failed')
        board.BuildConnectivity()
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
        board.Save(BOARD)
        n = len(board.GetTracks())
        vias = sum(1 for t in board.GetTracks() if t.GetClass() == 'PCB_VIA')
        print(f'imported {sys.argv[2]}: {n - vias} track segments, {vias} vias')


if __name__ == '__main__':
    main()
