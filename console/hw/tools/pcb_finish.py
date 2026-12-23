#!/usr/bin/env python3
"""Board finishing for console.kicad_pcb (rerunnable: edits the board in place, keeps placement).

- Outline: rectangle with rounded corners (CORNER_R) on Edge.Cuts. JLCPCB mills the outline, so
  outside corners need no minimum radius; parts are checked to stay clear of the arcs.
- Title on F.Silkscreen: "McDebugin Console", the hardware revision (schematic title block), and
  a filled silkscreen box after it to write a two-digit number on by hand.
- Key switches: the key name (Value) inside the switch outline, below the stem.
- Inner-layer planes refilled to the new outline.
- Reference designators: every part's reference on its silkscreen side, 1.0 mm high, 0.15 mm
  stroke (JLCPCB minimum), horizontal. A reference that overlaps copper, another part's courtyard,
  another reference or the board edge is moved to the first free spot around its part.

Run with KiCad 10's Python, from console/hw, with the board closed in the GUI:
    <kicad>.AppImage python3.11 tools/pcb_finish.py
"""
import os
import re
import sys

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
PCB = os.path.join(HERE, '..', 'console.kicad_pcb')
SCH = os.path.join(HERE, '..', 'console.kicad_sch')

CORNER_R = 3.0          # mm
EDGE_W = 0.1            # outline line width
REF_H, REF_W = 1.0, 0.15
REF_H_MIN = 0.8         # JLCPCB absolute minimum height, used only where 1.0 mm does not fit
EDGE_CLEAR = 0.5        # silkscreen and parts to board edge
GAP = 0.25              # reference to its own part
TITLE_TAG = 'pcb_finish'  # marks the items this script owns (in the text, via a group name)

mm = pcbnew.FromMM
tomm = pcbnew.ToMM


def rect(x0, y0, x1, y1):
    return [min(x0, x1), min(y0, y1), max(x0, x1), max(y0, y1)]


def overlap(a, b, m=0.0):
    return not (a[2] + m <= b[0] or b[2] + m <= a[0] or a[3] + m <= b[1] or b[3] + m <= a[1])


def bbox_mm(b):
    return rect(tomm(b.GetLeft()), tomm(b.GetTop()), tomm(b.GetRight()), tomm(b.GetBottom()))


def hw_revision():
    m = re.search(r'\(rev "([^"]*)"\)', open(SCH).read())
    return m.group(1) if m else '?'


# ---- outline ------------------------------------------------------------------------------------

def outline(board):
    old = [d for d in board.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts]
    bb = board.GetBoardEdgesBoundingBox()
    # the old outline's centre lines (the bounding box includes half the line width)
    hw = max(tomm(d.GetWidth()) for d in old) / 2
    x0, y0 = tomm(bb.GetLeft()) + hw, tomm(bb.GetTop()) + hw
    x1, y1 = tomm(bb.GetRight()) - hw, tomm(bb.GetBottom()) - hw
    x0, y0, x1, y1 = (round(v * 40) / 40 for v in (x0, y0, x1, y1))  # 0.025 mm grid
    for d in old:
        board.Remove(d)
    r = CORNER_R

    def seg(a, b):
        s = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1])))
        s.SetEnd(pcbnew.VECTOR2I(mm(b[0]), mm(b[1])))
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(mm(EDGE_W))
        board.Add(s)

    def arc(cx, cy, start, end):
        s = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_ARC)
        s.SetCenter(pcbnew.VECTOR2I(mm(cx), mm(cy)))
        s.SetStart(pcbnew.VECTOR2I(mm(start[0]), mm(start[1])))
        s.SetEnd(pcbnew.VECTOR2I(mm(end[0]), mm(end[1])))
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(mm(EDGE_W))
        board.Add(s)

    seg((x0 + r, y0), (x1 - r, y0))
    seg((x1, y0 + r), (x1, y1 - r))
    seg((x1 - r, y1), (x0 + r, y1))
    seg((x0, y1 - r), (x0, y0 + r))
    # arcs go clockwise on screen (y down) from start to end around the centre
    arc(x1 - r, y0 + r, (x1 - r, y0), (x1, y0 + r))
    arc(x1 - r, y1 - r, (x1, y1 - r), (x1 - r, y1))
    arc(x0 + r, y1 - r, (x0 + r, y1), (x0, y1 - r))
    arc(x0 + r, y0 + r, (x0, y0 + r), (x0 + r, y0))
    return x0, y0, x1, y1


def inside_board(r_, edge, clear):
    """Rectangle r_ inside the rounded outline with clearance."""
    x0, y0, x1, y1 = edge
    if r_[0] < x0 + clear or r_[1] < y0 + clear or r_[2] > x1 - clear or r_[3] > y1 - clear:
        return False
    rr = CORNER_R - clear
    for cx, cy, px, py in ((x0 + CORNER_R, y0 + CORNER_R, r_[0], r_[1]),
                           (x1 - CORNER_R, y0 + CORNER_R, r_[2], r_[1]),
                           (x0 + CORNER_R, y1 - CORNER_R, r_[0], r_[3]),
                           (x1 - CORNER_R, y1 - CORNER_R, r_[2], r_[3])):
        if (px < x0 + CORNER_R if cx == x0 + CORNER_R else px > x1 - CORNER_R) and \
           (py < y0 + CORNER_R if cy == y0 + CORNER_R else py > y1 - CORNER_R):
            if (px - cx) ** 2 + (py - cy) ** 2 > rr ** 2:
                return False
    return True


# ---- title --------------------------------------------------------------------------------------

def title(board, edge, obstacles, add=True):
    for d in list(board.GetDrawings()) if add else []:
        if d.GetClass() == 'PCB_TEXT' and d.GetLayer() == pcbnew.F_SilkS and \
                ('bench board' in d.GetText() or 'McDebugin' in d.GetText() or
                 d.GetText().startswith('HW rev')):
            board.Remove(d)
        elif d.GetClass() == 'PCB_SHAPE' and d.GetLayer() == pcbnew.F_SilkS and d.IsSolidFill():
            board.Remove(d)  # the number box (the only filled silkscreen shape on the board)
    rev = hw_revision()
    box_w, box_h = 9.0, 6.0     # two handwritten digits (the strip under the keypad is 7.6 mm)
    name = 'McDebugin Console'
    ver = f'HW rev {rev}'
    gap = 2.5
    x0, y0, x1, y1 = edge
    # One line along the bottom edge: the lowest free strip, as central as possible; 2.0 mm
    # text, else 1.8 mm. Text widths: the KiCad stroke font advances about 0.9 x height.
    best = None
    for th in (2.0, 1.8):
        name_w = len(name) * th * 0.9
        ver_w = len(ver) * th * 0.9
        total = name_w + gap + ver_w + gap + box_w
        for yc in [y1 - EDGE_CLEAR - box_h / 2 - 0.3 - k * 0.25 for k in range(60)]:
            fits = []
            for k in range(int((x1 - x0 - total) / 0.25)):
                xs = x0 + k * 0.25
                area = rect(xs - 0.3, yc - box_h / 2 - 0.3, xs + total + 0.3, yc + box_h / 2 + 0.3)
                if inside_board(area, edge, EDGE_CLEAR) and \
                        not any(overlap(area, o) for o in obstacles):
                    fits.append(xs)
            if fits:
                xs = min(fits, key=lambda v: abs(v + total / 2 - (x0 + x1) / 2))
                best = (th, yc, xs, name_w)
                break
        if best:
            break
    if not best:
        sys.exit('no free strip for the title near the bottom edge')
    th, yc, xs, name_w = best
    tw = 0.3 if th >= 2.0 else 0.27  # stroke about 1:6.5 of the height

    def text(s, x):
        t = pcbnew.PCB_TEXT(board)
        t.SetText(s)
        t.SetLayer(pcbnew.F_SilkS)
        t.SetTextSize(pcbnew.VECTOR2I(mm(th), mm(th)))
        t.SetTextThickness(mm(tw))
        t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)
        t.SetVertJustify(pcbnew.GR_TEXT_V_ALIGN_CENTER)
        t.SetPosition(pcbnew.VECTOR2I(mm(x), mm(yc)))
        board.Add(t)
        return t

    bx = xs + name_w + gap + len(ver) * th * 0.9 + gap
    if not add:
        return rect(xs, yc - box_h / 2, bx + box_w, yc + box_h / 2), (name, ver, yc)
    text(name, xs)
    text(ver, xs + name_w + gap)
    box = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_RECT)
    box.SetStart(pcbnew.VECTOR2I(mm(bx), mm(yc - box_h / 2)))
    box.SetEnd(pcbnew.VECTOR2I(mm(bx + box_w), mm(yc + box_h / 2)))
    box.SetLayer(pcbnew.F_SilkS)
    box.SetFilled(True)
    box.SetWidth(mm(0.15))
    board.Add(box)
    return rect(xs, yc - box_h / 2, bx + box_w, yc + box_h / 2), (name, ver, yc)


# ---- references ---------------------------------------------------------------------------------

def pad_rects(board):
    out = []
    for f in board.GetFootprints():
        for p in f.Pads():
            out.append((f.GetReference(), bbox_mm(p.GetBoundingBox())))
    return out


def courtyard(f):
    side = pcbnew.F_CrtYd if f.GetSide() == 0 else pcbnew.B_CrtYd
    poly = f.GetCourtyard(side)
    if poly.OutlineCount() == 0:
        return bbox_mm(f.GetBoundingBox(False))
    return bbox_mm(poly.BBox())


def place_refs(board, edge, keepout):
    fps = list(board.GetFootprints())
    pads = pad_rects(board)
    courts = {f.GetReference(): courtyard(f) for f in fps}
    placed = [keepout]
    moved, small, failed, over_body = [], [], [], []
    # biggest parts first: they have the fewest good spots
    fps.sort(key=lambda f: -(courts[f.GetReference()][2] - courts[f.GetReference()][0]) *
             (courts[f.GetReference()][3] - courts[f.GetReference()][1]))
    for f in fps:
        ref = f.GetReference()
        t = f.Reference()
        t.SetVisible(True)
        t.SetLayer(pcbnew.F_SilkS if f.GetSide() == 0 else pcbnew.B_SilkS)
        t.SetTextThickness(mm(REF_W))
        t.SetTextAngle(pcbnew.EDA_ANGLE(0, pcbnew.DEGREES_T))
        t.SetKeepUpright(True)
        t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_CENTER)
        t.SetVertJustify(pcbnew.GR_TEXT_V_ALIGN_CENTER)
        c = courts[ref]
        others = [r for k, r in courts.items() if k != ref]
        own_silk = [bbox_mm(g.GetBoundingBox()) for g in f.GraphicalItems()
                    if g.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS) and
                    g.GetClass() != 'PCB_TEXT']

        relax = [False]  # last resort: may lie over another part's body, never on copper

        def ok(r_):
            if not inside_board(r_, edge, EDGE_CLEAR):
                return False
            if any(overlap(r_, pr, 0.15) for _, pr in pads):
                return False
            if not relax[0] and any(overlap(r_, o) for o in others):
                return False
            if any(overlap(r_, o, 0.2) for o in placed):
                return False
            if any(overlap(r_, o, 0.15) for o in own_silk):
                return False
            return True

        def try_at(h, x, y, ang=0):
            t.SetTextAngle(pcbnew.EDA_ANGLE(ang, pcbnew.DEGREES_T))
            t.SetTextSize(pcbnew.VECTOR2I(mm(h), mm(h)))
            t.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
            r_ = bbox_mm(t.GetBoundingBox())
            return r_ if ok(r_) else None

        cur = t.GetPosition()
        found = None
        # horizontal first, next to the part, then sliding along its sides; then vertical text
        # beside it (reading upwards); then further out; then the 0.8 mm minimum height
        for h in (REF_H, REF_H_MIN):
            tw = len(ref) * h * 0.9
            cx, cy = (c[0] + c[2]) / 2, (c[1] + c[3]) / 2
            cands = [(tomm(cur.x), tomm(cur.y), 0)] if h == REF_H else []
            for out in (0.0, 1.0, 2.0):
                for d in (0.0, 1.5, 3.0, 4.5, 6.0):  # slide along each side
                    g = GAP + out
                    cands += [(cx + s * d, c[1] - g - h / 2, 0) for s in (1, -1)]      # above
                    cands += [(cx + s * d, c[3] + g + h / 2, 0) for s in (1, -1)]      # below
                    cands += [(c[0] - g - tw / 2, cy + s * d, 0) for s in (1, -1)]     # left
                    cands += [(c[2] + g + tw / 2, cy + s * d, 0) for s in (1, -1)]     # right
                    cands += [(c[0] - g - h / 2, cy + s * d, 90) for s in (1, -1)]     # left, up
                    cands += [(c[2] + g + h / 2, cy + s * d, 90) for s in (1, -1)]     # right, up
            # nearest free spot to the part first (the label must point at its own part)
            first, rest = cands[:1] if h == REF_H else [], cands[1:] if h == REF_H else cands
            rest.sort(key=lambda v: (v[0] - cx) ** 2 + (v[1] - cy) ** 2 + (4 if v[2] else 0))
            cands = first + rest
            for x, y, ang in cands:
                r_ = try_at(h, x, y, ang)
                if r_:
                    found = (h, x, y, r_)
                    break
            if found:
                break
        if not found:
            relax[0] = True
            for x, y, ang in cands:  # the last list: 0.8 mm
                r_ = try_at(REF_H_MIN, x, y, ang)
                if r_:
                    found = (REF_H_MIN, x, y, r_)
                    over_body.append(ref)
                    break
        if not found:
            # leave it where it was, at full size, and report it
            t.SetTextAngle(pcbnew.EDA_ANGLE(0, pcbnew.DEGREES_T))
            t.SetTextSize(pcbnew.VECTOR2I(mm(REF_H), mm(REF_H)))
            t.SetPosition(cur)
            failed.append(ref)
            placed.append(bbox_mm(t.GetBoundingBox()))
            continue
        h, x, y, r_ = found
        if abs(x - tomm(cur.x)) > 1e-3 or abs(y - tomm(cur.y)) > 1e-3:
            moved.append(ref)
        if h != REF_H:
            small.append(ref)
        placed.append(r_)
    return len(fps), moved, small, failed, over_body


def key_legends(board):
    """Key switches show their key name (Value) on the silkscreen, inside the switch outline below
    the stem, clear of its outline and pads."""
    n = 0
    for f in board.GetFootprints():
        if not f.GetReference().startswith('SW') or len(f.GetValue()) > 6:
            continue
        v = f.Value()
        if not v.IsVisible() or 'Cherry' not in f.GetFPIDAsString():
            continue
        # the footprint origin is pin 1; the stem hole is the 4 mm hole nearest the middle of the
        # switch (2u footprints also have large stabilizer holes)
        c = courtyard(f)
        cx, cy = mm((c[0] + c[2]) / 2), mm((c[1] + c[3]) / 2)
        holes = [q for q in f.Pads() if q.GetDrillSize().x >= mm(3.9)]
        stem = min(holes, key=lambda q: (q.GetPosition().x - cx) ** 2 + (q.GetPosition().y - cy) ** 2)
        p = stem.GetPosition()
        v.SetTextAngle(pcbnew.EDA_ANGLE(0, pcbnew.DEGREES_T))
        v.SetTextSize(pcbnew.VECTOR2I(mm(1.5), mm(1.5)))
        v.SetTextThickness(mm(0.2))
        v.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_CENTER)
        v.SetVertJustify(pcbnew.GR_TEXT_V_ALIGN_CENTER)
        v.SetPosition(pcbnew.VECTOR2I(p.x, p.y + mm(4.2)))  # stem hole radius 2 mm
        n += 1
    return n


def check_parts_in_outline(board, edge):
    """Every pad's actual shape (its polygon's vertices) inside the rounded outline, 0.3 mm clear."""
    bad = []
    for f in board.GetFootprints():
        for p in f.Pads():
            poly = p.GetEffectivePolygon(pcbnew.F_Cu if p.IsOnLayer(pcbnew.F_Cu) else pcbnew.B_Cu,
                                         pcbnew.ERROR_INSIDE)
            for i in range(poly.OutlineCount()):
                o = poly.Outline(i)
                for k in range(o.PointCount()):
                    v = o.CPoint(k)
                    x, y = tomm(v.x), tomm(v.y)
                    if not inside_board([x, y, x, y], edge, 0.3):
                        bad.append(f'{f.GetReference()}.{p.GetNumber()}')
                        break
                else:
                    continue
                break
    return sorted(set(bad))


def main():
    board = pcbnew.LoadBoard(PCB)
    edge = outline(board)
    courts = [courtyard(f) for f in board.GetFootprints()]
    pads = [r for _, r in pad_rects(board)]
    # KiCad 10.0.7's Python binding loses the item types after the title is added (items come
    # back as bare SwigPyObjects), so find the title's place first and add it last
    keepout, (name, ver, yc) = title(board, edge, courts + pads, add=False)
    legends = key_legends(board)
    n, moved, small, failed, over_body = place_refs(board, edge, keepout)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())  # planes follow the new outline
    bad = check_parts_in_outline(board, edge)
    title(board, edge, courts + pads)
    board.Save(PCB)
    x0, y0, x1, y1 = edge
    print(f'outline {x1 - x0:.2f} x {y1 - y0:.2f} mm, corner radius {CORNER_R} mm')
    print(f'title "{name}  {ver}  [box]" at y {yc - y0:.1f} mm from the top edge')
    print(f'{n} references: {len(moved)} moved, {len(small)} at {REF_H_MIN} mm, '
          f'{len(failed)} without a free spot {failed}')
    if small:
        print('  0.8 mm:', ' '.join(small))
    if over_body:
        print('  over another part\'s body (not copper):', ' '.join(over_body))
    print(f'{legends} key legends inside their switch outlines; zones refilled')
    print('pads outside the rounded outline:', bad or 'none')


if __name__ == '__main__':
    main()
