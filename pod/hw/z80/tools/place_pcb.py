#!/usr/bin/env python3
"""Placement study for the Z80 pod: builds z80-pod.kicad_pcb from the schematic netlist.

Run with KiCad's Python (pcbnew), from pod/hw/z80:

    K=<kicad AppImage>
    $K kicad-cli sch export netlist --format kicadsexpr -o /tmp/pod.net z80-pod.kicad_sch
    $K python3.11 tools/place_pcb.py /tmp/pod.net

The board is the area of the target's DIP-40 socket (pin 1 at the origin of the placement
frame, rows 15.24 mm apart, pin 20/21 end at +y) plus a USB-C overhang at the pin 20/21 end. ICs
and connectors are placed by hand (PLACE); every other part goes to the nearest free spot next to
the IC it connects to (ANCHOR, or the IC it shares a signal net with), on the side given. Free
means: no courtyard overlap on that side, no hole of the other side, inside the board.

Tracks are not routed. Like gen_schematic.py, this is a bootstrap: once the board has been edited
in KiCad, the .kicad_pcb is the source and this script must not be rerun over it.
"""
import math
import os
import sys

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kisexpr import find, find1, parse  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.normpath(os.path.join(HERE, '..'))
FPDIR = os.environ.get('KICAD_FOOTPRINT_DIR',
                       '/tmp/.mount_kicadremp17350511091871881925/usr/share/kicad/footprints')
PODLIB = os.path.join(TOP, 'lib', 'pod.pretty')
OX, OY = 100.0, 100.0                  # pin 1 in board coordinates (mm)
ROW = 15.24
PIN20_Y = 19 * 2.54
J1_Y = 50.6                            # USB-C centre; receptacle front at the board edge
BOARD = (-1.4, -1.4, ROW + 1.4, J1_Y + 5.0)   # x0, y0, x1, y1 in the placement frame
EDGE_GAP = 0.25                        # courtyard to board edge
GRID = 0.25

# ---- hand placement: ref -> (x, y, rotation, side) in the placement frame ----
PLACE = {
    'J3': (0, 0, 0, 'F'),
    'U7': (ROW / 2, 22.6, 0, 'F'),        # FPGA, centred between the rows
    # translators next to their DIP pins (A8-A15: pins 1-5, 38-40; A0-A7: pins 30-37)
    'U11': (3.9, 3.0, 0, 'F'),
    'U10': (11.4, 6.9, 0, 'F'),
    'U15': (3.2, 12.9, 0, 'F'),           # CLK (pin 6)
    'U9': (3.9, 33.3, 0, 'F'),            # D0-D7 (pins 7-15)
    'U13': (11.4, 33.3, 0, 'F'),          # /M1 /RFSH /HALT /BUSACK
    'U14': (11.4, 40.2, 0, 'F'),          # /WAIT /INT /NMI /BUSREQ /RESET
    'U12': (3.9, 40.2, 0, 'F'),           # /MREQ /IORQ /RD /WR (pins 19-22)
    'J1': (ROW / 2, J1_Y, 0, 'F'),        # USB-C at the pin 20/21 end
    # bottom side
    'U1': (3.4, 51.6, 90, 'B'), 'U2': (7.6, 51.6, 90, 'B'), 'U3': (11.8, 51.6, 90, 'B'),
    'U16': (3.6, 27.9, 0, 'B'),           # VXL LDO near pin 11 (+5 V)
    'U17': (12.2, 37.6, 0, 'B'),          # /RESET driver near pin 26
    'U8': (4.3, 9.6, 0, 'B'), 'Y1': (11.2, 13.4, 0, 'B'),
    'U18': (11.0, 41.6, 0, 'B'), 'U19': (5.4, 39.2, 90, 'B'),
}
# passives whose only nets are supplies: the IC they decouple
ANCHOR = {
    'J2': 'U8', 'U4': 'J1', 'U5': 'J1', 'U6': 'U5',
    'C1': 'J1', 'C2': 'J1', 'C3': 'U4', 'C4': 'U4', 'C5': 'U5', 'C6': 'U5',
    'C33': 'U8', 'C34': 'Y1', 'C41': 'U15', 'C42': 'U15', 'C43': 'U16', 'C44': 'U16',
    'C45': 'U16', 'C46': 'U17', 'C47': 'U18', 'C48': 'U19',
    'C35': 'U9', 'C36': 'U10', 'C37': 'U11', 'C38': 'U12', 'C39': 'U13', 'C40': 'U14',
    'R24': 'U16', 'FB1': 'U7', 'NT1': 'U12',
}
for i in list(range(7, 33)):
    ANCHOR[f'C{i}'] = 'U7'                # FPGA core, VCCA, VCCIO decoupling: under the BGA
SIDE = {r: 'B' for r in ['J2', 'U4', 'U5', 'U6'] + [f'C{i}' for i in range(3, 33)] + ['FB1', 'R4', 'C33', 'C34', 'C43',
                                                            'C44', 'C45', 'R24', 'C46', 'C47',
                                                            'C48', 'C49', 'R26', 'R27', 'R28',
                                                            'R29', 'R15', 'R16', 'R25', 'R23',
                                                            'R1', 'R2', 'R3']}
ORDER_FIRST = ['J2', 'U4', 'U5', 'U6'] + [f'C{i}' for i in range(7, 33)] + ['FB1']   # decoupling before the rest

SUPPLIES = {'GND', '+1V2', '+1V2A', '+3V3', 'VBUS', 'TGT_5V', '/Target/VXL'}


def mm(v):
    return pcbnew.FromMM(v)


def load_netlist(path):
    n = parse(open(path).read())
    comps = {}
    for c in find(find1(n, 'components'), 'comp'):
        sp = find1(c, 'sheetpath')
        comps[find1(c, 'ref')[1]] = {
            'value': find1(c, 'value')[1], 'fp': find1(c, 'footprint')[1],
            'path': find1(sp, 'tstamps')[1] + find1(c, 'tstamps')[1],
            'sheet': find1(sp, 'names')[1],
            'fields': {find1(fl, 'name')[1]: (fl[2] if len(fl) > 2 else '')
                       for fl in find(find1(c, 'fields') or ['fields'], 'field')
                       if find1(fl, 'name')[1] not in ('Footprint',)},
            'no_bom': any(find1(p, 'name')[1] == 'exclude_from_bom' for p in find(c, 'property'))}
    nets = {}
    for nt in find(find1(n, 'nets'), 'net'):
        nets[find1(nt, 'name')[1]] = [(find1(d, 'ref')[1], find1(d, 'pin')[1])
                                      for d in find(nt, 'node')]
    return comps, nets


def make_plug_footprint():
    """DIP-40 plug of two 1x20 machined-pin strips: DIP-40 pads, courtyards on the rows only."""
    src = pcbnew.FootprintLoad(os.path.join(FPDIR, 'Package_DIP.pretty'), 'DIP-40_W15.24mm')
    fp = pcbnew.FOOTPRINT(None)
    fp.SetFPID(pcbnew.LIB_ID('pod', 'Z80_Plug_DIP-40_W15.24mm'))
    fp.SetLibDescription('Z80 DIP-40 plug: two 1x20 2.54 mm machined-pin strips (e.g. Mill-Max '
                         '350 series), rows 15.24 mm apart. Strip bodies on the bottom side.')
    fp.SetKeywords('DIP-40 plug pin strip Z80 pod')
    fp.SetAttributes(pcbnew.FP_THROUGH_HOLE)
    for p in src.Pads():
        q = pcbnew.PAD(p)
        q.SetParent(fp)
        fp.Add(q)
    fp.Reference().SetPosition(pcbnew.VECTOR2I(mm(-2.5), mm(-2.0)))
    fp.Reference().SetLayer(pcbnew.F_SilkS)
    fp.Value().SetPosition(pcbnew.VECTOR2I(mm(ROW / 2), mm(PIN20_Y + 2.5)))
    fp.Value().SetLayer(pcbnew.F_Fab)

    def rect(layer, x0, y0, x1, y1, w=0.05):
        s = pcbnew.PCB_SHAPE(fp, pcbnew.SHAPE_T_RECT)
        s.SetStart(pcbnew.VECTOR2I(mm(x0), mm(y0)))
        s.SetEnd(pcbnew.VECTOR2I(mm(x1), mm(y1)))
        s.SetLayer(layer)
        s.SetWidth(mm(w))
        fp.Add(s)
    for x in (0, ROW):
        rect(pcbnew.F_CrtYd, x - 1.05, -1.05, x + 1.05, PIN20_Y + 1.05)   # pads
        rect(pcbnew.B_CrtYd, x - 1.5, -1.5, x + 1.5, PIN20_Y + 1.5)       # strip body
        rect(pcbnew.B_Fab, x - 1.27, -1.27, x + 1.27, PIN20_Y + 1.27, 0.1)
        rect(pcbnew.F_SilkS, x - 1.12, -1.12, x + 1.12, PIN20_Y + 1.12, 0.12)
    # pin 1 mark
    s = pcbnew.PCB_SHAPE(fp, pcbnew.SHAPE_T_CIRCLE)
    s.SetCenter(pcbnew.VECTOR2I(mm(-1.9), mm(0)))
    s.SetEnd(pcbnew.VECTOR2I(mm(-1.75), mm(0)))
    s.SetLayer(pcbnew.F_SilkS)
    s.SetWidth(mm(0.12))
    fp.Add(s)
    os.makedirs(PODLIB, exist_ok=True)
    pcbnew.PCB_IO_KICAD_SEXPR().FootprintSave(PODLIB, fp)


# JLCPCB JLC06161H-3313: 1.6 mm, 1 oz outer, 0.5 oz inner (https://jlcpcb.com/impedance, read
# 2026-12-08). Signal / GND / signal / signal / +3V3 (+1V2 island) / signal: the thin 3313 prepregs
# put each outer layer 0.1 mm over a plane; In2 and In3 share a 0.11 mm 2116 prepreg (route them
# crosswise).
STACKUP = """	(stackup
		(layer "F.SilkS" (type "Top Silk Screen"))
		(layer "F.Paste" (type "Top Solder Paste"))
		(layer "F.Mask" (type "Top Solder Mask") (thickness 0.01))
		(layer "F.Cu" (type "copper") (thickness 0.035))
		(layer "dielectric 1" (type "prepreg") (thickness 0.0994) (material "3313")
			(epsilon_r 4.1) (loss_tangent 0.02))
		(layer "In1.Cu" (type "copper") (thickness 0.0152))
		(layer "dielectric 2" (type "core") (thickness 0.55) (material "FR4")
			(epsilon_r 4.6) (loss_tangent 0.02))
		(layer "In2.Cu" (type "copper") (thickness 0.0152))
		(layer "dielectric 3" (type "prepreg") (thickness 0.1088) (material "2116")
			(epsilon_r 4.16) (loss_tangent 0.02))
		(layer "In3.Cu" (type "copper") (thickness 0.0152))
		(layer "dielectric 4" (type "core") (thickness 0.55) (material "FR4")
			(epsilon_r 4.6) (loss_tangent 0.02))
		(layer "In4.Cu" (type "copper") (thickness 0.0152))
		(layer "dielectric 5" (type "prepreg") (thickness 0.0994) (material "3313")
			(epsilon_r 4.1) (loss_tangent 0.02))
		(layer "B.Cu" (type "copper") (thickness 0.035))
		(layer "B.Mask" (type "Bottom Solder Mask") (thickness 0.01))
		(layer "B.Paste" (type "Bottom Solder Paste"))
		(layer "B.SilkS" (type "Bottom Silk Screen"))
		(copper_finish "ENIG")
		(dielectric_constraints no)
	)
"""


def add_stackup(path):
    """pcbnew's Python has no easy stack-up API: insert it into (setup ...) as text."""
    s = open(path).read()
    if '(stackup' not in s:
        s = s.replace('\t(setup\n', '\t(setup\n' + STACKUP, 1)
        open(path, 'w').write(s)


def load_fp(fpid):
    lib, name = fpid.split(':')
    d = PODLIB if lib == 'pod' else os.path.join(FPDIR, lib + '.pretty')
    fp = pcbnew.FootprintLoad(d, name)
    if fp is None:
        raise SystemExit(f'footprint {fpid} not found')
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    return fp


class Occupancy:
    def __init__(self):
        self.rects = {'F': [], 'B': []}

    @staticmethod
    def overlap(a, b):
        return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]

    def free(self, side, r):
        x0, y0, x1, y1 = BOARD
        if r[0] < x0 + EDGE_GAP or r[1] < y0 + EDGE_GAP or r[2] > x1 - EDGE_GAP or \
                r[3] > y1 - EDGE_GAP:
            return False
        return not any(self.overlap(r, o) for o in self.rects[side])

    def add(self, side, r):
        self.rects[side].append(r)


def frame_rect(b):
    """BOX2I (board coords) -> (x0, y0, x1, y1) in the placement frame."""
    return (pcbnew.ToMM(b.GetLeft()) - OX, pcbnew.ToMM(b.GetTop()) - OY,
            pcbnew.ToMM(b.GetRight()) - OX, pcbnew.ToMM(b.GetBottom()) - OY)


def courtyard(fp, side):
    layer = pcbnew.F_CrtYd if side == 'F' else pcbnew.B_CrtYd
    s = fp.GetCourtyard(layer)
    if s.OutlineCount():
        return [frame_rect(s.Outline(i).BBox()) for i in range(s.OutlineCount())]
    return [frame_rect(fp.GetBoundingBox(False))]


def holes(fp):
    out = []
    for p in fp.Pads():
        if p.GetDrillSize().x > 0:
            c = p.GetPosition()
            r = pcbnew.ToMM(max(p.GetDrillSize().x, p.GetSize(pcbnew.F_Cu).x)) / 2 + 0.2
            x, y = pcbnew.ToMM(c.x) - OX, pcbnew.ToMM(c.y) - OY
            out.append((x - r, y - r, x + r, y + r))
    return out


def put(fp, x, y, rot, side):
    if side == 'B' and not fp.IsFlipped():
        fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
    fp.SetPosition(pcbnew.VECTOR2I(mm(OX + x), mm(OY + y)))
    fp.SetOrientationDegrees(rot)


def main(netfile):
    comps, nets = load_netlist(netfile)
    make_plug_footprint()
    comps['J3']['fp'] = 'pod:Z80_Plug_DIP-40_W15.24mm'

    board = pcbnew.BOARD()
    board.SetCopperLayerCount(6)
    for layer, kind in ((pcbnew.In1_Cu, pcbnew.LT_POWER), (pcbnew.In2_Cu, pcbnew.LT_SIGNAL),
                        (pcbnew.In3_Cu, pcbnew.LT_SIGNAL), (pcbnew.In4_Cu, pcbnew.LT_POWER)):
        board.SetLayerType(layer, kind)
    ds = board.GetDesignSettings()
    ds.SetBoardThickness(mm(1.6))
    # 0.65 mm BGA escape: 0.1 mm track and space, 0.35/0.15 mm vias (one track between two vias
    # under the BGA; the 0.1 mm ring keeps the hole 0.2 mm from other copper at 0.1 mm clearance;
    # JLCPCB charges extra for a 0.15 mm drill)
    nc = ds.m_NetSettings.GetDefaultNetclass()
    nc.SetClearance(mm(0.1))
    nc.SetTrackWidth(mm(0.1))
    nc.SetViaDiameter(mm(0.35))
    nc.SetViaDrill(mm(0.15))
    ds.m_MinClearance = mm(0.1)
    ds.m_TrackMinWidth = mm(0.1)
    ds.m_ViasMinSize = mm(0.25)
    ds.m_MinThroughDrill = mm(0.2)
    ds.m_CopperEdgeClearance = mm(0.3)
    netinfo = {}
    for name in nets:
        ni = pcbnew.NETINFO_ITEM(board, name)
        board.Add(ni)
        netinfo[name] = ni
    pin_net = {}
    for name, nodes in nets.items():
        for ref, pin in nodes:
            pin_net[(ref, pin)] = name

    fps = {}
    for ref, c in comps.items():
        fp = load_fp(c['fp'])
        fp.SetReference(ref)
        fp.SetValue(c['value'])
        fp.SetPath(pcbnew.KIID_PATH(c['path'].rstrip('/')))
        for k, v in c['fields'].items():
            fp.SetField(k, v)
            fp.GetField(k).SetVisible(False)
        fp.SetExcludedFromBOM(c['no_bom'])
        fp.SetSheetname(c['sheet'].strip('/').split('/')[-1] if c['sheet'] != '/' else '')
        for p in fp.Pads():
            n = pin_net.get((ref, p.GetNumber()))
            if n:
                p.SetNet(netinfo[n])
        board.Add(fp)
        fps[ref] = fp

    occ = Occupancy()
    report = []

    def commit(ref, side):
        fp = fps[ref]
        for r in courtyard(fp, side):
            occ.add(side, r)
        other = 'B' if side == 'F' else 'F'
        for r in holes(fp):
            occ.add(other, r)
        if ref == 'J3':   # strip bodies (bottom) and pads (top) both block their side
            for r in courtyard(fp, other):
                occ.add(other, r)

    for ref, (x, y, rot, side) in PLACE.items():
        fp = fps[ref]
        put(fp, x, y, rot, side)
        other = 'B' if side == 'F' else 'F'
        for r in courtyard(fp, side):
            if ref not in ('J3', 'J1') and not occ.free(side, r):
                report.append(f'{ref}: hand placement overlaps or leaves the board {r}')
        for r in holes(fp):
            if ref != 'J3' and not occ.free(other, r):
                report.append(f'{ref}: hole hits a part on the other side {r}')
        commit(ref, side)

    # anchors for the rest: explicit, else the placed IC sharing the most signal nets
    def anchor(ref):
        if ref in ANCHOR:
            return ANCHOR[ref]
        mine = {n for (r, _), n in pin_net.items() if r == ref} - SUPPLIES
        best, score = None, 0
        for other in placed:
            if other == 'J3':
                continue
            s = len(mine & {n for (r, _), n in pin_net.items() if r == other})
            if s > score:
                best, score = other, s
        if best is None:
            # series/pull-up arrays touching only the DIP: nearest DIP pin
            best = 'J3'
        return best

    placed = [r for r in PLACE]   # hand-placed first, then auto-placed parts in order
    rest = [r for r in comps if r not in PLACE]
    rest.sort(key=lambda r: (ORDER_FIRST.index(r) if r in ORDER_FIRST else len(ORDER_FIRST), r))
    unplaced = []
    for ref in rest:
        fp = fps[ref]
        side = SIDE.get(ref, 'F')
        a = anchor(ref)
        if a == 'J3':
            # target point: centroid of the DIP pins this part touches
            pts = [p.GetPosition() for p in fps['J3'].Pads()
                   if pin_net.get(('J3', p.GetNumber())) in
                   {n for (r, _), n in pin_net.items() if r == ref}]
            if not pts:
                raise SystemExit(f'{ref}: no anchor (add it to ANCHOR)')
            ax = sum(pcbnew.ToMM(p.x) for p in pts) / len(pts) - OX
            ay = sum(pcbnew.ToMM(p.y) for p in pts) / len(pts) - OY
            ax = min(max(ax, 2.5), ROW - 2.5)
        else:
            c = fps[a].GetPosition()
            ax, ay = pcbnew.ToMM(c.x) - OX, pcbnew.ToMM(c.y) - OY
        best = None
        for side_try in (side, 'B' if side == 'F' else 'F'):
            for k in range(0, 140):
                ring = []
                for i in range(-k, k + 1):
                    for j in (-k, k):
                        ring += [(i, j), (j, i)]
                ring = sorted(set(ring), key=lambda t: math.hypot(*t))
                for i, j in ring:
                    for rot in (0, 90):
                        put(fp, ax + i * GRID, ay + j * GRID, rot, side_try)
                        rs = courtyard(fp, side_try)
                        if all(occ.free(side_try, r) for r in rs) and all(
                                occ.free('B' if side_try == 'F' else 'F', h) for h in holes(fp)):
                            best = (ax + i * GRID, ay + j * GRID, rot, side_try)
                            break
                    if best:
                        break
                if best:
                    break
            if best:
                break
        if best:
            put(fp, *best)
            commit(ref, best[3])
            placed.append(ref)
            if best[3] != side:
                report.append(f'{ref}: no room on {side}, placed on {best[3]}')
        else:
            unplaced.append(ref)
            put(fp, ROW + 10, 0, 0, 'F')

    # outline
    x0, y0, x1, y1 = BOARD
    for (a, b, c, d) in [(x0, y0, x1, y0), (x1, y0, x1, y1), (x1, y1, x0, y1), (x0, y1, x0, y0)]:
        s = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(pcbnew.VECTOR2I(mm(OX + a), mm(OY + b)))
        s.SetEnd(pcbnew.VECTOR2I(mm(OX + c), mm(OY + d)))
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(mm(0.1))
        board.Add(s)

    # planes: In1 GND everywhere; In4 +3V3 with a +1V2 island under the FPGA (core balls)
    def zone(net, layer, pts, prio):
        z = pcbnew.ZONE(board)
        z.SetLayer(layer)
        z.SetNet(netinfo[net])
        z.SetAssignedPriority(prio)
        z.SetLocalClearance(mm(0.2))
        z.SetMinThickness(mm(0.15))
        z.SetThermalReliefGap(mm(0.2))
        z.SetThermalReliefSpokeWidth(mm(0.25))
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        ol = z.Outline()
        ol.NewOutline()
        for x, y in pts:
            ol.Append(mm(OX + x), mm(OY + y))
        board.Add(z)
    x0, y0, x1, y1 = BOARD
    full = [(x0 + 0.3, y0 + 0.3), (x1 - 0.3, y0 + 0.3), (x1 - 0.3, y1 - 0.3), (x0 + 0.3, y1 - 0.3)]
    zone('GND', pcbnew.In1_Cu, full, 0)
    zone('+3V3', pcbnew.In4_Cu, full, 0)
    c = fps['U7'].GetPosition()
    cx, cy = pcbnew.ToMM(c.x) - OX, pcbnew.ToMM(c.y) - OY
    zone('+1V2', pcbnew.In4_Cu, [(cx - 3.0, cy - 3.0), (cx + 3.0, cy - 3.0), (cx + 3.0, cy + 3.0),
                                 (cx - 3.0, cy + 3.0)], 1)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())

    # no room for silkscreen designators: references go to the fab layers
    for ref, fp in fps.items():
        if ref not in ('J1', 'J3'):
            fp.Reference().SetLayer(pcbnew.B_Fab if fp.IsFlipped() else pcbnew.F_Fab)
            fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(0.5), mm(0.5)))
            fp.Reference().SetTextThickness(mm(0.08))
            fp.Reference().SetPosition(fp.GetPosition())

    out = os.path.join(TOP, 'z80-pod.kicad_pcb')
    pcbnew.SaveBoard(out, board)
    add_stackup(out)
    area = (x1 - x0) * (y1 - y0)
    used = {s: sum((r[2] - r[0]) * (r[3] - r[1]) for r in occ.rects[s]) for s in 'FB'}
    print(f'board {x1 - x0:.2f} x {y1 - y0:.2f} mm = {area:.0f} mm2; courtyards F {used["F"]:.0f} '
          f'B {used["B"]:.0f} mm2 (incl. DIP rows and holes)')
    for line in report:
        print(line)
    print('unplaced:', ' '.join(unplaced) or 'none')
    return 1 if unplaced else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
