#!/usr/bin/env python3
"""Imports the FPGA symbol: SnapMagic's T20F169C3 symbol, renamed to T20F169I4.

The C3, C4, I3 and I4 grades share one package and ball map (Efinity has one T20F169 device), so
the symbol is the same; only the name, value and MPN change.

SnapMagic's license does not allow redistributing the downloaded models, and this repository is
public. So the download (T20F169C3/) and the converted library (lib/snapmagic/) are git-ignored.
The symbol reaches the repository only as the copy embedded in the schematic, which the license
allows ("once integrated into a schematic design"). The footprint is KiCad's own
TFBGA-169_9x9mm_Layout13x13_P0.65mm, not SnapMagic's.

To rebuild the library on a new machine: download the T20F169C3 KiCad model from
https://www.snapeda.com/parts/T20F169C3/Efinix/view-part/ into T20F169C3/, then run this script
(python3 tools/import_fpga_sym.py) before tools/gen_schematic.py.

Checks: every ball in lib/T20F169_balls.csv (from Efinity 2026.2) is a pin of the symbol and the
pin names match the pad names (SnapMagic numbers repeated supply pins: GND_1__3 = GND).
"""
import csv
import os
import re
import subprocess
import sys

from kisexpr import Q, dump, find, find1, parse

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.normpath(os.path.join(HERE, '..'))
SRC = os.path.join(TOP, 'T20F169C3', 'T20F169C3.kicad_sym')
OUT = os.path.join(TOP, 'lib', 'snapmagic', 'T20F169I4.kicad_sym')
KICAD = os.environ.get('KICAD_APPIMAGE',
                       '/mnt/shared-data/linux-programs/kicad/kicad-10.0.7-x86_64.AppImage')
OLD, NEW = 'T20F169C3', 'T20F169I4'
FOOTPRINT = 'Package_BGA:TFBGA-169_9x9mm_Layout13x13_P0.65mm'


def main():
    lib = parse(open(SRC, encoding='utf-8-sig').read())
    sym = find(lib, 'symbol')[0]
    # pin check against the Efinity ball map
    ref = {r['ball']: r['pad'] for r in csv.DictReader(open(os.path.join(TOP, 'lib',
                                                                        'T20F169_balls.csv')))}
    pins = {}
    for u in find(sym, 'symbol'):
        for p in find(u, 'pin'):
            pins[find1(p, 'number')[1]] = find1(p, 'name')[1]
    assert set(pins) == set(ref), (set(pins) ^ set(ref))
    bad = [(b, pins[b], ref[b]) for b in ref if re.sub(r'(_\d+)?(__\d+)?$', '', pins[b]) != ref[b]
           and pins[b] != ref[b]]
    assert not bad, bad
    # rename
    sym[1] = Q(NEW)
    for u in find(sym, 'symbol'):
        u[1] = Q(u[1].replace(OLD, NEW))
    for p in find(sym, 'property'):
        if p[1] in ('Value', 'MPN'):
            p[2] = Q(NEW)
        elif p[1] == 'Footprint':
            p[2] = Q(FOOTPRINT)
        elif p[1] == 'Datasheet':
            p[2] = Q('https://www.efinixinc.com/docs/trion20-ds-v6.0.pdf')
        elif p[1] == 'DESCRIPTION':
            p[2] = Q('Efinix Trion T20 FPGA, 19,728 LEs, 169-ball FBGA 9 x 9 mm 0.65 mm, '
                     'industrial, speed grade 4 (symbol: SnapMagic T20F169C3, same ball map)')
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    if os.path.exists(OUT):
        os.remove(OUT)  # kicad-cli does not overwrite
    tmp = OUT.replace('.kicad_sym', '_src.kicad_sym')
    with open(tmp, 'w') as f:
        f.write(dump(lib) + '\n')
    # bring the 2021 file format up to KiCad 10's, so it embeds cleanly in the schematic
    subprocess.run([KICAD, 'kicad-cli', 'sym', 'upgrade', '--force', '-o', OUT, tmp], check=True,
                   stdout=subprocess.DEVNULL)
    os.remove(tmp)
    print(f'wrote {OUT}: {len(pins)} pins in {len(find(sym, "symbol"))} units, ball map OK')


if __name__ == '__main__':
    sys.exit(main())
