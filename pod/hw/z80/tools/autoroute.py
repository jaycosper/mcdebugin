#!/usr/bin/env python3
"""Autoroutes z80-pod.kicad_pcb with a local Freerouting binary.

Run with KiCad's Python (pcbnew), from pod/hw/z80, after place_pcb.py and fanout_bga.py:

    FREEROUTING=<freerouting>/bin/freerouting $K python3.11 tools/autoroute.py [minutes] [board]

1. Export the board as Specctra DSN (the BGA fan-out vias are locked, so they go in as fixed).
2. Run Freerouting headless with a job time limit (default 60 minutes) and a 90 um minimum neck
   width (JLCPCB's 0.09 mm track); it saves its best result when the time is up.
3. Import the session (.ses), set every 0.35/0.2 mm via to 0.35/0.15 mm, refill the zones, save.
   The DSN carries only copper clearance, and Freerouting sometimes pairs the signal via's 0.35 mm
   pad with the power via's 0.2 mm drill; the 0.15 mm drill restores the 0.1 mm ring, so 0.1 mm
   copper clearance keeps every hole 0.2 mm (JLCPCB) from other copper.

Freerouting's own files go to $TMPDIR (or /tmp). Run DRC afterwards; finish the rest by hand.
"""
import os
import subprocess
import sys
import tempfile

import pcbnew

TOP = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))


def main(minutes=60, path=os.path.join(TOP, 'z80-pod.kicad_pcb')):
    exe = os.environ.get('FREEROUTING')
    if not exe:
        sys.exit('set FREEROUTING to the Freerouting binary (freerouting-<v>-linux-x64/bin/freerouting)')
    work = tempfile.mkdtemp(prefix='autoroute-')
    dsn, ses = os.path.join(work, 'board.dsn'), os.path.join(work, 'board.ses')
    board = pcbnew.LoadBoard(path)
    if not pcbnew.ExportSpecctraDSN(board, dsn):
        sys.exit('DSN export failed')
    hh, mm = divmod(int(minutes), 60)
    cmd = [exe, '--gui.enabled=false', f'--router.job_timeout={hh:02d}:{mm:02d}:00',
           '--router.neck_width_um=90', '-de', dsn, '-do', ses, '-mp', '100']
    print('running', ' '.join(cmd), f'(log {work}/freerouting.log)', flush=True)
    with open(os.path.join(work, 'freerouting.log'), 'w') as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, check=True)
    if not os.path.exists(ses):
        sys.exit('Freerouting wrote no session')
    board = pcbnew.LoadBoard(path)
    if not pcbnew.ImportSpecctraSES(board, ses):
        sys.exit('SES import failed')
    fixed = 0
    for v in board.GetTracks():
        if v.GetClass() == 'PCB_VIA' and abs(pcbnew.ToMM(v.GetWidth(pcbnew.F_Cu)) - 0.35) < 1e-3 \
                and abs(pcbnew.ToMM(v.GetDrillValue()) - 0.2) < 1e-3:
            v.SetDrill(pcbnew.FromMM(0.15))
            fixed += 1
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(path, board)
    with open(os.path.join(work, 'freerouting.log')) as f:
        last = [ln for ln in f if 'stage completed' in ln]
    print(last[-1].strip() if last else 'no summary in the log')
    print(f'imported; {fixed} vias 0.35/0.2 -> 0.35/0.15 mm; saved {path}')
    return 0


if __name__ == '__main__':
    sys.exit(main(*(sys.argv[1:2] or [60]), *sys.argv[2:3]))
