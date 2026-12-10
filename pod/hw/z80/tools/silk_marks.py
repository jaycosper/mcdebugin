#!/usr/bin/env python3
"""Adds the top-side silkscreen markings to z80-pod.kicad_pcb: a pin-1 arrow for the Z80 socket
and a large "Z80" above the FPGA.

Run with KiCad's Python (pcbnew), from pod/hw/z80, any time after place_pcb.py (silkscreen does
not affect routing): $K python3.11 tools/silk_marks.py [board]

The markings are kept in a group named GROUP; a rerun replaces them. Each one is checked against
top-side pads, holes and the board edge (CLEAR mm) and the script stops if one would collide.
"""
import os
import sys

import pcbnew

TOP = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
GROUP = 'silk_marks'
CLEAR = 0.2          # silk to exposed copper, holes and board edge (mm)
PIN1_REF = 'J3'      # the DIP-40 plug


def mm(v):
    return pcbnew.FromMM(v)


def text(board, s, size, thick, x, y, justify):
    t = pcbnew.PCB_TEXT(board)
    t.SetText(s)
    t.SetLayer(pcbnew.F_SilkS)
    t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
    t.SetTextThickness(mm(thick))
    t.SetBold(True)
    t.SetHorizJustify(justify)
    t.SetVertJustify(pcbnew.GR_TEXT_V_ALIGN_CENTER)
    t.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    return t


def polygon(board, pts):
    s = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_POLY)
    s.SetLayer(pcbnew.F_SilkS)
    s.SetFilled(True)
    s.SetWidth(mm(0.1))
    s.SetPolyPoints([pcbnew.VECTOR2I(mm(x), mm(y)) for x, y in pts])
    return s


def obstacles(board):
    """Boxes (mm) that top silkscreen must keep CLEAR of: top pads (with their mask) and holes."""
    out = []
    for fp in board.GetFootprints():
        for p in fp.Pads():
            npth = p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH
            if p.IsOnLayer(pcbnew.F_Mask) or p.IsOnLayer(pcbnew.F_Cu) or npth or p.HasHole():
                bb = p.GetBoundingBox()
                out.append((f'{fp.GetReference()}.{p.GetNumber()}',
                            *(pcbnew.ToMM(v) for v in (bb.GetX(), bb.GetY(), bb.GetRight(),
                                                        bb.GetBottom()))))
    return out


def bbox(item):
    """Inked extent: a text's bounding box includes line spacing, its stroked shape does not."""
    if isinstance(item, pcbnew.PCB_TEXT):
        return item.GetEffectiveTextShape().BBox()
    return item.GetBoundingBox()


def check(board, item, name):
    bb = bbox(item)
    x0, y0, x1, y1 = (pcbnew.ToMM(v) for v in (bb.GetX(), bb.GetY(), bb.GetRight(), bb.GetBottom()))
    e = board.GetBoardEdgesBoundingBox()
    ex0, ey0, ex1, ey1 = (pcbnew.ToMM(v) for v in (e.GetX(), e.GetY(), e.GetRight(), e.GetBottom()))
    bad = [] if (x0 >= ex0 + CLEAR and y0 >= ey0 + CLEAR and x1 <= ex1 - CLEAR
                 and y1 <= ey1 - CLEAR) else ['board edge']
    bad += [n for n, a0, b0, a1, b1 in obstacles(board)
            if x0 < a1 + CLEAR and a0 < x1 + CLEAR and y0 < b1 + CLEAR and b0 < y1 + CLEAR]
    if bad:
        sys.exit(f'{name} ({x0:.2f}, {y0:.2f})-({x1:.2f}, {y1:.2f}) collides with {bad}')
    print(f'{name}: ({x0:.2f}, {y0:.2f})-({x1:.2f}, {y1:.2f})')


def main(path=os.path.join(TOP, 'z80-pod.kicad_pcb')):
    board = pcbnew.LoadBoard(path)
    for g in list(board.Groups()):
        if g.GetName() == GROUP:
            for item in list(g.GetItems()):
                board.Remove(item)
            board.Remove(g)
    fps = {fp.GetReference(): fp for fp in board.GetFootprints()}
    pad1 = next(p for p in fps[PIN1_REF].Pads() if p.GetNumber() == '1')
    px, py = (pcbnew.ToMM(v) for v in (pad1.GetPosition().x, pad1.GetPosition().y))
    fpga = fps['U7'].GetBoundingBox(False, False)
    fx = pcbnew.ToMM(fpga.GetCenter().x)

    group = pcbnew.PCB_GROUP(board)
    group.SetName(GROUP)
    board.Add(group)
    items = []

    # Pin 1: a filled arrow pointing at the pad from the right, then "PIN 1", in the strip
    # between the board edge and U11 (the arrow sits 0.45 mm above the pad's centre).
    ay = py - 0.45
    x = px + 1.35                       # arrow tip, clear of the plug's silk outline
    arrow = polygon(board, [(x, ay), (x + 1.1, ay - 0.6), (x + 1.1, ay - 0.22), (x + 2.2, ay - 0.22),
                            (x + 2.2, ay + 0.22), (x + 1.1, ay + 0.22), (x + 1.1, ay + 0.6)])
    items.append((arrow, 'pin-1 arrow'))
    items.append((text(board, 'PIN 1', 1.1, 0.22, x + 2.5, ay, pcbnew.GR_TEXT_H_ALIGN_LEFT),
                  'pin-1 text'))

    # "Z80": large, above the FPGA, between U15 / the Tag-Connect hole and the resistor row.
    # Centred on the FPGA, then shifted right as far as needed to clear U15's pads.
    z = text(board, 'Z80', 2.6, 0.45, fx, 112.85, pcbnew.GR_TEXT_H_ALIGN_CENTER)
    board.Add(z)
    left = pcbnew.ToMM(bbox(z).GetX())
    u15 = max(pcbnew.ToMM(p.GetBoundingBox().GetRight()) for p in fps['U15'].Pads())
    if left < u15 + CLEAR:
        z.Move(pcbnew.VECTOR2I(mm(u15 + CLEAR + 0.05 - left), 0))
    board.Remove(z)
    items.append((z, 'Z80'))

    for item, name in items:
        board.Add(item)
        group.AddItem(item)
        check(board, item, name)
    pcbnew.SaveBoard(path, board)
    print('saved', path)
    return 0


if __name__ == '__main__':
    sys.exit(main(*sys.argv[1:2]))
