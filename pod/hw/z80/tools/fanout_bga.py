#!/usr/bin/env python3
"""Fans out the FPGA's BGA (U7, 0.65 mm pitch) in z80-pod.kicad_pcb before autorouting.

Run with KiCad's Python (pcbnew), from pod/hw/z80, after place_pcb.py and before Freerouting:

    $K python3.11 tools/fanout_bga.py [z80-pod.kicad_pcb]

1. Every ball with a real net (a net with more than one pad), except the outer ring, gets a locked
   0.35/0.15 mm through via in its pad (via-in-pad: JLCPCB fills and caps vias on 6-layer boards).
   A 0.65 mm grid of 0.35 mm vias leaves 0.3 mm between them: one 0.1 mm track with 0.1 mm
   clearance on every layer. The outer ring escapes on the top layer and is left to the router.
2. A bottom-side part whose pads would touch a via of another net (the decoupling under the BGA)
   moves to the nearest spot, within MOVE_MAX and at 0/90/180/270 degrees, where its pads touch only
   vias of their own nets and its courtyard is free.
3. A part that cannot move keeps its place; the balls under it get a dog-bone instead (via on a
   free diagonal between the balls, 0.1 mm top-layer stub), else they are left to the router.

The vias and stubs are locked, so Freerouting keeps them ("protect" in the DSN). A rerun first
removes the locked vias and tracks of an earlier run (locked items within the BGA's courtyard);
moved parts stay where they are. Like place_pcb.py this is a bootstrap step, not for a board that
has been edited by hand.
"""
import collections
import math
import os
import sys

import pcbnew

REF = 'U7'
PITCH = 0.65
VIA_D, VIA_DRILL = 0.35, 0.15   # 0.1 mm ring: 0.1 mm copper clearance = 0.2 mm from the hole
STUB_W = 0.1
HOLE_GAP = 0.2              # JLCPCB via hole to hole
HOLE_CLR = 0.2              # JLCPCB via hole to other copper (board setup "hole clearance")
MOVE_STEP, MOVE_MAX = 0.05, 6.0   # mm
TOP = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))


def mm(v):
    return pcbnew.FromMM(v)


def clr(a, b):
    """Copper clearance between a and b: the larger netclass clearance, and for a via enough
    that its hole keeps HOLE_CLR from the other item's copper."""
    c = max(a.GetOwnClearance(pcbnew.F_Cu), b.GetOwnClearance(pcbnew.F_Cu))
    for v, o in ((a, b), (b, a)):
        if v.GetClass() == 'PCB_VIA' and o.GetClass() != 'PCB_VIA':
            c = max(c, mm(HOLE_CLR) - (v.GetWidth(pcbnew.F_Cu) - v.GetDrillValue()) // 2)
    return c


def box(b):
    return (b.GetLeft(), b.GetTop(), b.GetRight(), b.GetBottom())


def overlap(a, b):
    return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]


class Fanout:
    def __init__(self, board):
        self.board = board
        self.u = board.FindFootprintByReference(REF)
        self.vias = []
        self.edge = box(board.GetBoardEdgesBoundingBox())

    def via(self, pos, net):
        v = pcbnew.PCB_VIA(self.board)
        v.SetViaType(pcbnew.VIATYPE_THROUGH)
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
        v.SetPosition(pos)
        v.SetWidth(mm(VIA_D))
        v.SetDrill(mm(VIA_DRILL))
        v.SetNetCode(net)
        v.SetLocked(True)
        return v

    def stub(self, a, b, net):
        t = pcbnew.PCB_TRACK(self.board)
        t.SetStart(a)
        t.SetEnd(b)
        t.SetWidth(mm(STUB_W))
        t.SetLayer(pcbnew.F_Cu)
        t.SetNetCode(net)
        t.SetLocked(True)
        return t

    def near_vias(self, pos, r):
        return [v for v in self.vias if (v.GetPosition() - pos).EuclideanNorm() < r]

    def pad_clashes(self, p, vias=None):
        """Vias of another net within clearance of pad p (on its outer copper layers)."""
        out = []
        reach = max(p.GetSize(pcbnew.F_Cu).x, p.GetSize(pcbnew.F_Cu).y) + mm(1)
        for v in (vias if vias is not None else self.near_vias(p.GetPosition(), reach)):
            if v.GetNetCode() == p.GetNetCode():
                continue
            for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
                if p.IsOnLayer(layer) and v.GetEffectiveShape(layer).Collide(
                        p.GetEffectiveShape(layer), clr(v, p)):
                    out.append(v)
                    break
        return out

    @staticmethod
    def courtyard(fp):
        """Bottom courtyard outlines of fp, one box each (the DIP plug has two pin strips)."""
        fp.BuildCourtyardCaches()
        s = fp.GetCourtyard(pcbnew.B_CrtYd)
        return [box(s.Outline(i).BBox()) for i in range(s.OutlineCount())]

    # ── 1. via in every inner ball pad ──
    def vias_in_pads(self, balls):
        for p in balls:
            v = self.via(p.GetPosition(), p.GetNetCode())
            self.vias.append(v)

    # ── 2. move clashing bottom parts ──
    def move_parts(self):
        moved, stuck = [], []
        bottom = [fp for fp in self.board.GetFootprints() if fp.IsFlipped()]
        for fp in bottom:
            if not any(self.pad_clashes(p) for p in fp.Pads()):
                continue
            others = [r for o in self.board.GetFootprints() if o is not fp
                      for r in self.courtyard(o)]
            # through-hole pads of other parts (the DIP plug) also block the bottom
            holes = [box(p.GetBoundingBox()) for o in self.board.GetFootprints() if o is not fp
                     for p in o.Pads() if p.GetDrillSize().x > 0]
            x0, y0 = fp.GetPosition().x, fp.GetPosition().y
            rot0 = fp.GetOrientationDegrees()
            best = None
            n = int(MOVE_MAX / MOVE_STEP)
            cands = sorted(((dx, dy) for dx in range(-n, n + 1) for dy in range(-n, n + 1)),
                           key=lambda d: d[0] * d[0] + d[1] * d[1])
            for dx, dy in cands:
                dist = math.hypot(dx, dy) * MOVE_STEP
                if dist > MOVE_MAX:
                    continue
                if best and dist > best[0]:
                    break
                for rot in (rot0, rot0 + 90, rot0 + 180, rot0 + 270):
                    fp.SetOrientationDegrees(rot % 360)
                    fp.SetPosition(pcbnew.VECTOR2I(x0 + mm(dx * MOVE_STEP),
                                                   y0 + mm(dy * MOVE_STEP)))
                    cys = self.courtyard(fp) or [box(fp.GetBoundingBox(False))]
                    if any(cy[0] < self.edge[0] + mm(0.25) or cy[1] < self.edge[1] + mm(0.25) or
                           cy[2] > self.edge[2] - mm(0.25) or cy[3] > self.edge[3] - mm(0.25)
                           for cy in cys):
                        continue
                    if any(overlap(cy, o) for cy in cys for o in others + holes):
                        continue
                    if any(self.pad_clashes(p) for p in fp.Pads()):
                        continue
                    best = (dist, fp.GetPosition(), rot % 360)
                    break
                if best:
                    break
            if best:
                fp.SetPosition(best[1])
                fp.SetOrientationDegrees(best[2])
                moved.append(f'{fp.GetReference()} {best[0]:.2f} mm')
            else:
                fp.SetPosition(pcbnew.VECTOR2I(x0, y0))
                fp.SetOrientationDegrees(rot0)
                stuck.append(fp)
        return moved, stuck

    # ── 3. dog-bones for balls under parts that could not move ──
    def dogbones(self, stuck, ballpads):
        dog, failed = 0, []
        bad = []
        for fp in stuck:
            for p in fp.Pads():
                bad += self.pad_clashes(p)
        c = self.u.GetPosition()
        h = mm(PITCH / 2)
        seen = set()
        for v in bad:
            key = (v.GetPosition().x, v.GetPosition().y)
            if key in seen:
                continue
            seen.add(key)
            self.vias = [w for w in self.vias
                         if (w.GetPosition().x, w.GetPosition().y) != key]
            ball = ballpads[(v.GetPosition().x, v.GetPosition().y)]
            pos, net = ball.GetPosition(), ball.GetNetCode()
            d = pos - c
            sx, sy = (1 if d.x >= 0 else -1), (1 if d.y >= 0 else -1)
            for dx, dy in ((sx, sy), (sx, -sy), (-sx, sy), (-sx, -sy)):
                vp = pcbnew.VECTOR2I(pos.x + dx * h, pos.y + dy * h)
                nv, st = self.via(vp, net), self.stub(pos, vp, net)
                if self.fits(nv, st, ball):
                    self.vias.append(nv)
                    self.board.Add(st)
                    dog += 1
                    break
            else:
                failed.append(f'{ball.GetNumber()} ({ball.GetNetname()})')
        return dog, failed

    def fits(self, v, st, ball):
        for o in self.board.GetFootprints():
            for p in o.Pads():
                if p is ball or p.GetNetCode() == v.GetNetCode():
                    continue
                for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
                    if not p.IsOnLayer(layer):
                        continue
                    ps = p.GetEffectiveShape(layer)
                    if v.GetEffectiveShape(layer).Collide(ps, clr(v, p)):
                        return False
                    if layer == pcbnew.F_Cu and st.GetEffectiveShape(layer).Collide(ps, clr(st, p)):
                        return False
        for w in self.near_vias(v.GetPosition(), mm(1.5)):
            d = (w.GetPosition() - v.GetPosition()).EuclideanNorm()
            if d < mm(VIA_DRILL + HOLE_GAP):
                return False
            if w.GetNetCode() != v.GetNetCode():
                if d < mm(VIA_D) + clr(v, w):
                    return False
                if st.GetEffectiveShape(pcbnew.F_Cu).Collide(w.GetEffectiveShape(pcbnew.F_Cu),
                                                            clr(st, w)):
                    return False
        return True


def main(path):
    board = pcbnew.LoadBoard(path)
    f = Fanout(board)
    u = f.u
    court = u.GetCourtyard(pcbnew.F_CrtYd).BBox()
    old = [t for t in board.GetTracks() if t.IsLocked() and court.Contains(t.GetPosition())]
    for t in old:
        board.Remove(t)

    npads = collections.Counter(p.GetNetCode() for fp in board.GetFootprints() for p in fp.Pads())
    c = u.GetPosition()
    balls, outer = [], 0
    for p in u.Pads():
        if p.GetNetCode() <= 0 or npads[p.GetNetCode()] < 2:
            continue
        d = p.GetPosition() - c
        i, j = round(pcbnew.ToMM(d.x) / PITCH) + 6, round(pcbnew.ToMM(d.y) / PITCH) + 6
        if min(i, j, 12 - i, 12 - j) == 0:
            outer += 1
        else:
            balls.append(p)
    ballpads = {(p.GetPosition().x, p.GetPosition().y): p for p in balls}

    f.vias_in_pads(balls)
    moved, stuck = f.move_parts()
    dog, failed = f.dogbones(stuck, ballpads)
    for v in f.vias:
        board.Add(v)

    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(path, board)
    print(f'{REF}: removed {len(old)} old items; outer ring {outer} (router), '
          f'via in pad {len(f.vias) - dog}, dog-bone {dog}')
    print('moved:', ', '.join(moved) or 'none')
    print('could not move:', ' '.join(fp.GetReference() for fp in stuck) or 'none')
    print('no via (left to the router):', ' '.join(failed) or 'none')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(TOP, 'z80-pod.kicad_pcb')))
