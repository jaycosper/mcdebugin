#!/usr/bin/env python3
"""First placement of the console bench board (console.kicad_pcb), from the schematic netlist.

Front-panel arrangement follows the hand sketches (2026-12-07), changed 2026-12-08: power switch
on the left side near the top; DC jack, probe BNC and pod link USB-C on the top edge; display
below them with the status LEDs to its left; microSD on the left edge; keypad below the display
(requirements 4.3).

Placement only: no tracks. Connectors, keys, LEDs and ICs get fixed positions; every passive is
put next to the pads it connects to (decoupling caps next to an IC supply pin), on the nearest free
spot. Inner layers: In1 = GND plane, In2 = +3V3 plane.

Run with KiCad 10's Python (pcbnew), from console/hw:
    K=<kicad>.AppImage
    $K kicad-cli sch export netlist --format kicadsexpr -o /tmp/console.net console.kicad_sch
    KICAD_FOOTPRINT_DIR=<kicad>/share/kicad/footprints \
        $K python3.11 tools/gen_pcb.py /tmp/console.net

Like gen_schematic.py, this is a record of how the first placement was made: once the board has
been edited in KiCad, do not rerun it (it overwrites console.kicad_pcb).
"""
import math
import os
import sys

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kisexpr import find, find1, parse  # noqa: E402

FP_DIR = os.environ.get('KICAD_FOOTPRINT_DIR')
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'console.kicad_pcb')

# Board, mm. Origin of the board = (X0, Y0) on the page.
X0, Y0 = 20.0, 20.0
W = 122.0
TOP = 28.0                     # connector strip at the top edge
# Display module (AITRIP 3.5" ST7796S, 9-pin header on a short edge): 95 x 59 mm (user,
# 2026-12-08), landscape, centred on the board and so above the keypad.
DISP_W, DISP_H = 95.0, 59.0
DISP_X, DISP_Y = (W - DISP_W) / 2, TOP + 2.0
# Keypad (requirements 4.3): 4 columns on the 19.05 mm key pitch, centred under the display.
U = 19.05
KEY_CX = DISP_X + DISP_W / 2 - 1.5 * U
KEY_Y0 = DISP_Y + DISP_H + 14.0      # F row centre (11.0 until the case hood wall needed 3 mm more)
KEY_GAP = 3.95                       # extra gap between the F row and the rest: 5 mm between keycaps
H = math.ceil(KEY_Y0 + KEY_GAP + 6 * U + U / 2 + 5.0)

KEYS = {  # key -> (column, row); fractional = 2u keys (centre between two positions)
    'F1': (0, 0), 'F2': (1, 0), 'F3': (2, 0), 'F4': (3, 0),
    'D': (0, 1), 'E': (1, 1), 'F': (2, 1), 'A1': (3, 1),
    'A': (0, 2), 'B': (1, 2), 'C': (2, 2), 'A2': (3, 2),
    '7': (0, 3), '8': (1, 3), '9': (2, 3), 'A3': (3, 3),
    '4': (0, 4), '5': (1, 4), '6': (2, 4), 'A4': (3, 4),
    '1': (0, 5), '2': (1, 5), '3': (2, 5), 'ENTER': (3, 5.5),
    '0': (0.5, 6), 'A5': (2, 6),
}


def key_xy(key):
    c, r = KEYS[key]
    y = KEY_Y0 + (r * U + KEY_GAP if r > 0 else 0)
    return KEY_CX + c * U, y


# Edge connectors: ref -> (edge, position along the edge, mouth direction of the footprint as
# drawn in the library, local coordinate of the face that goes flush with the board edge).
# The face values come from the library drawings (F.Fab / courtyard), to be checked against the
# part drawings.
EDGE = {
    'SW1': ('left', 8.0, '+y', 6.0),     # power switch (EG1224) on the left side near the top;
                                         # body 1.4 mm past the edge so its legs keep clear
    'J1': ('top', 24.0, '-x', -13.7),    # DC jack (BarrelJack_Horizontal)
    'J7': ('top', 58.0, '-y', -17.4),    # probe BNC (TE 1478035); on the board it was then moved 3 mm out past the top edge so the plug reaches through the case wall
    'J4': ('top', 96.0, '+y', 5.2),      # pod link USB-C, top right (user, 2026-12-08)
    'J6': ('left', KEY_Y0, '+y', 8.9),   # microSD, card sticks out
}

# Other fixed parts: ref -> (x, y, rotation, side)
FIXED = {
    'U2': (W / 2, DISP_Y + DISP_H / 2, 0),                    # MCU under the display
    'J5': (DISP_X + 2.54, DISP_Y + DISP_H / 2 - 10.16, 0),    # display header, left end of module
    'J2': (W - 8.0, KEY_Y0 + 30.0, 0),                       # SWD, right of the keypad
    'J3': (W - 8.0, KEY_Y0 + 48.0, 0),                       # console UART
    'SW2': (W - 8.0, KEY_Y0 + 70.0, 0),                      # RESET
    'SW3': (W - 8.0, KEY_Y0 + 90.0, 0),                      # USER
    'U9': (76.0, 8.0, 0),                                     # probe comparators
    'U10': (76.0, 18.0, 0),
    'U1': (38.0, 12.0, 0),                                    # 3.3 V LDO next to the DC jack
    'U3': (90.0, DISP_Y + 8.0, 0),                            # LVDS receiver/driver, below J4
    'U4': (104.0, DISP_Y + 8.0, 0),                           # probe LVDS driver
    'U5': (112.0, 18.0, 0),                                   # pod power switch
}
# Mounting holes (schematic H1-H10, M3 plated on GND). The keypad gets four holes where four keys
# meet (the gap there clears an M3 pad) and one on each side, so the key area is supported.
HOLES = {
    'H1': (4.0, 24.0), 'H2': (W - 4.0, TOP + 4.0), 'H3': (4.0, H - 4.0), 'H4': (W - 4.0, H - 4.0),
    'H5': (KEY_CX - 1.5 * U + 9.0, KEY_Y0 + KEY_GAP + 3.5 * U),       # left of the keypad
    'H6': (KEY_CX + 3.5 * U + 6.0, KEY_Y0 + KEY_GAP + 3.5 * U),       # right of the keypad
    'H7': (KEY_CX + 0.5 * U, KEY_Y0 + KEY_GAP + 1.5 * U),
    'H8': (KEY_CX + 2.5 * U, KEY_Y0 + KEY_GAP + 1.5 * U),
    'H9': (KEY_CX + 0.5 * U, KEY_Y0 + KEY_GAP + 4.5 * U),
    'H10': (KEY_CX + 2.5 * U, KEY_Y0 + KEY_GAP + 4.5 * U),
}
LED_X = 7.0               # status LED column, left of the display (requirements 4.2)
LED_ORDER = ['PWR_LED_A', 'LED_LINK', 'LED_CLK', 'LED_TGT_PWR', 'LED_SD']

POWER_NETS = {'GND', '+3V3', '+5V', 'VDDA', '+3V3A'}
MARGIN = 0.3              # mm between courtyards


def mm(v):
    return pcbnew.FromMM(v)


def pt(x, y):
    return pcbnew.VECTOR2I(mm(X0 + x), mm(Y0 + y))


def read_netlist(path):
    net = parse(open(path, encoding='utf-8').read())
    comps = []
    for c in find(find1(net, 'components'), 'comp'):
        sheet_ts = find1(find1(c, 'sheetpath'), 'tstamps')[1]
        comps.append({'ref': find1(c, 'ref')[1], 'value': find1(c, 'value')[1],
                      'fp': find1(c, 'footprint')[1],
                      'sheet': find1(find1(c, 'sheetpath'), 'names')[1],
                      'path': sheet_ts + find1(c, 'tstamps')[1],
                      'fields': {find1(f, 'name')[1]: (f[2] if len(f) > 2 and isinstance(f[2], str)
                                                       else '')
                                 for f in find(find1(c, 'fields') or ['fields'], 'field')}})
    pins = {}
    for n in find(find1(net, 'nets'), 'net'):
        name = find1(n, 'name')[1]
        for node in find(n, 'node'):
            pins[(find1(node, 'ref')[1], find1(node, 'pin')[1])] = name
    return comps, pins


class Placer:
    def __init__(self, board):
        self.board = board
        self.boxes = []       # (x0, y0, x1, y1) in board mm, occupied
        self.placed = set()

    def bbox(self, fp):
        cy = fp.GetCourtyard(pcbnew.F_CrtYd if fp.GetLayer() == pcbnew.F_Cu else pcbnew.B_CrtYd)
        b = cy.BBox() if cy.OutlineCount() else fp.GetBoundingBox(False)
        return (pcbnew.ToMM(b.GetLeft()) - X0, pcbnew.ToMM(b.GetTop()) - Y0,
                pcbnew.ToMM(b.GetRight()) - X0, pcbnew.ToMM(b.GetBottom()) - Y0)

    def put(self, fp, x, y, rot=0.0):
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(pt(x, y))
        self.boxes.append(self.bbox(fp))
        self.placed.add(fp.GetReference())

    def free(self, box):
        x0, y0, x1, y1 = box
        if x0 < 0.5 or y0 < 0.5 or x1 > W - 0.5 or y1 > H - 0.5:
            return False
        for a in self.boxes:
            if (x0 < a[2] + MARGIN and a[0] < x1 + MARGIN
                    and y0 < a[3] + MARGIN and a[1] < y1 + MARGIN):
                return False
        return True

    def near(self, fp, tx, ty, rots=(0.0, 90.0)):
        """Put fp on the free spot closest to (tx, ty)."""
        best = None
        for rot in rots:
            fp.SetOrientationDegrees(rot)
            fp.SetPosition(pt(tx, ty))
            b = self.bbox(fp)
            ox, oy = tx - (b[0] + b[2]) / 2, ty - (b[1] + b[3]) / 2   # centre offset of the box
            hw, hh = (b[2] - b[0]) / 2, (b[3] - b[1]) / 2
            step = 0.25
            for ring in range(0, 200):
                if best is not None and ring * step > best[0]:
                    break
                cand = []
                for i in range(-ring, ring + 1):
                    for dx, dy in ((i, -ring), (i, ring), (-ring, i), (ring, i)):
                        cand.append((dx * step, dy * step))
                for dx, dy in cand:
                    cx, cy = tx + dx, ty + dy
                    d = math.hypot(dx, dy)
                    if best is not None and d >= best[0]:
                        continue
                    if self.free((cx - ox - hw, cy - oy - hh, cx - ox + hw, cy - oy + hh)):
                        best = (d, cx, cy, rot)
        if best is None:
            raise SystemExit(f'no room for {fp.GetReference()} near {tx:.1f},{ty:.1f}')
        self.put(fp, best[1], best[2], best[3])


def pad_xy(pad):
    p = pad.GetPosition()
    return pcbnew.ToMM(p.x) - X0, pcbnew.ToMM(p.y) - Y0


def place_edge(pl, fp, edge, along, mouth, face):
    # rotation that turns the library mouth direction into the outward normal of the edge
    ang = {'+x': 0, '-y': 90, '-x': 180, '+y': 270}
    rot = (ang[{'top': '-y', 'bottom': '+y', 'left': '-x', 'right': '+x'}[edge]] - ang[mouth]) % 360
    # face position in footprint coordinates -> offset after rotation
    fx, fy = (face, 0.0) if mouth.endswith('x') else (0.0, face)
    r = math.radians(rot)
    ox = fx * math.cos(r) + fy * math.sin(r)
    oy = -fx * math.sin(r) + fy * math.cos(r)
    if edge == 'top':
        x, y = along, -oy
    elif edge == 'bottom':
        x, y = along, H - oy
    elif edge == 'left':
        x, y = -ox, along
    else:
        x, y = W - ox, along
    pl.put(fp, x, y, rot)


def mx_centre(fp):
    """Switch centre of a Cherry MX footprint: midway between its two 1.7 mm peg holes."""
    pegs = [p for p in fp.Pads() if p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH
            and abs(pcbnew.ToMM(p.GetDrillSize().x) - 1.7) < 0.1]
    a, b = pegs[0].GetPosition(), pegs[1].GetPosition()
    o = fp.GetPosition()
    return pcbnew.ToMM((a.x + b.x) // 2 - o.x), pcbnew.ToMM((a.y + b.y) // 2 - o.y)


def main():
    if not FP_DIR or len(sys.argv) != 2:
        sys.exit('usage: KICAD_FOOTPRINT_DIR=<kicad>/share/kicad/footprints '
                 'python3 tools/gen_pcb.py <netlist.net>')
    comps, pins = read_netlist(sys.argv[1])
    board = pcbnew.NewBoard(OUT)
    board.SetCopperLayerCount(4)
    ds = board.GetDesignSettings()
    ds.SetBoardThickness(mm(1.6))

    nets = {}
    for name in sorted(set(pins.values())):
        ni = pcbnew.NETINFO_ITEM(board, name)
        board.Add(ni)
        nets[name] = ni

    fps = {}
    for c in comps:
        lib, name = c['fp'].split(':')
        fp = pcbnew.FootprintLoad(os.path.join(FP_DIR, lib + '.pretty'), name)
        if fp is None:
            sys.exit(f'footprint {c["fp"]} not found')
        fp.SetFPID(pcbnew.LIB_ID(lib, name))
        fp.SetReference(c['ref'])
        fp.SetValue(c['value'])
        fp.SetPath(pcbnew.KIID_PATH(c['path']))
        for k, v in c['fields'].items():      # symbol fields (Datasheet, Description, MPN, ...)
            if k != 'Footprint':
                fp.SetField(k, v)
                fp.GetField(k).SetVisible(False)
        fp.SetSheetname(c['sheet'].strip('/').split('/')[-1] if c['sheet'] != '/' else '')
        fp.SetSheetfile('')
        board.Add(fp)
        for pad in fp.Pads():
            n = pins.get((c['ref'], pad.GetNumber()))
            if n:
                pad.SetNet(nets[n])
        fps[c['ref']] = (fp, c)

    pl = Placer(board)

    # 1. edge connectors
    for ref, (edge, along, mouth, face) in EDGE.items():
        place_edge(pl, fps[ref][0], edge, along, mouth, face)

    # 2. keys (Cherry MX) and their diodes, in the gap to the right of each switch
    sw_by_key = {c['value']: ref for ref, (fp, c) in fps.items()
                 if c['fp'].startswith('Button_Switch_Keyboard:')}
    for key, ref in sw_by_key.items():
        fp = fps[ref][0]
        fp.SetOrientationDegrees(0)
        fp.SetPosition(pt(0, 0))
        cx, cy = mx_centre(fp)
        kx, ky = key_xy(key)
        pl.put(fp, kx - cx, ky - cy)
        fp.Value().SetLayer(pcbnew.F_SilkS)
        fp.Value().SetVisible(True)
        fp.Value().SetPosition(pt(kx, ky + 7.6))
    for key, ref in sw_by_key.items():
        sw_net = pins[(ref, '2')]
        diode = next(r for (r, p), n in pins.items() if n == sw_net and r.startswith('D'))
        kx, ky = key_xy(key)
        dx = 9.53 if key != '0' else 19.05
        pl.near(fps[diode][0], kx + dx, ky, rots=(90.0,))

    # 3. fixed parts and mounting holes
    for ref, (x, y, rot) in FIXED.items():
        pl.put(fps[ref][0], x, y, rot)
    for ref, (x, y) in HOLES.items():
        pl.put(fps[ref][0], x, y)

    # 4. status LEDs in a column left of the display, top to bottom in LED_ORDER
    for i, net in enumerate(LED_ORDER):
        led = next(r for (r, p), n in pins.items()
                   if n.split('/')[-1] in (net, net + '_A') and r.startswith('D'))
        pl.put(fps[led][0], LED_X, DISP_Y + 6.0 + i * 10.0, 90.0)
        fps[led][0].Value().SetVisible(False)

    # 5. remaining ICs and actives near what they connect to, then passives
    def targets(ref):
        fp, c = fps[ref]
        pts_ = []
        for pad in fp.Pads():
            n = pins.get((ref, pad.GetNumber()))
            if not n or n in POWER_NETS:
                continue
            for (r, p), m in pins.items():
                if m == n and r != ref and r in pl.placed:
                    q = fps[r][0].FindPadByNumber(p)
                    if q:
                        pts_.append(pad_xy(q))
        return pts_

    decap_use = {}

    def decap_target(ref):
        """Bypass caps (only supply nets): next to the least-used supply pad of an IC on the
        same sheet."""
        fp, c = fps[ref]
        mynets = {pins.get((ref, p.GetNumber())) for p in fp.Pads()} - {None}
        cands = []
        for r, (f2, c2) in fps.items():
            if c2['sheet'] != c['sheet'] or not r.startswith('U') or r not in pl.placed:
                continue
            for q in f2.Pads():
                n = pins.get((r, q.GetNumber()))
                if n in mynets and n != 'GND':
                    cands.append((decap_use.get((r, q.GetNumber()), 0), r, q))
        if not cands:
            return None
        cands.sort(key=lambda t: (t[0], t[1], int(t[2].GetNumber())
                                  if t[2].GetNumber().isdigit() else 0))
        _, r, q = cands[0]
        decap_use[(r, q.GetNumber())] = decap_use.get((r, q.GetNumber()), 0) + 1
        x, y = pad_xy(q)
        ic = fps[r][0].GetPosition()
        icx, icy = pcbnew.ToMM(ic.x) - X0, pcbnew.ToMM(ic.y) - Y0
        d = math.hypot(x - icx, y - icy) or 1.0
        return x + (x - icx) / d * 2.0, y + (y - icy) / d * 2.0

    order = sorted((r for r in fps if r not in pl.placed),
                   key=lambda r: (0 if r[0] in 'UQY' else 1 if r[0] in 'DLF' else 2,
                                  r[0], int(''.join(ch for ch in r if ch.isdigit()) or 0)))
    pending = list(order)
    for _ in range(3):              # parts whose neighbours are not placed yet wait a round
        later = []
        for ref in pending:
            t = targets(ref)
            if not t:
                dt = decap_target(ref)
                if dt is None:
                    later.append(ref)
                    continue
                t = [dt]
            tx = sum(p[0] for p in t) / len(t)
            ty = sum(p[1] for p in t) / len(t)
            pl.near(fps[ref][0], tx, ty)
        pending = later
    for ref in pending:             # nothing to go by: park next to the MCU
        pl.near(fps[ref][0], FIXED['U2'][0], FIXED['U2'][1])

    # outline, mounting holes, display outline, planes, text
    def seg(layer, a, b, width=0.1):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(pt(*a))
        s.SetEnd(pt(*b))
        s.SetLayer(layer)
        s.SetWidth(mm(width))
        board.Add(s)

    def rect(layer, x0, y0, x1, y1, width=0.1):
        for a, b in (((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)),
                     ((x0, y1), (x0, y0))):
            seg(layer, a, b, width)

    def text(layer, s, x, y, size=1.5):
        t = pcbnew.PCB_TEXT(board)
        t.SetText(s)
        t.SetLayer(layer)
        t.SetPosition(pt(x, y))
        t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
        t.SetTextThickness(mm(size * 0.15))
        board.Add(t)

    rect(pcbnew.Edge_Cuts, 0, 0, W, H, 0.05)
    rect(pcbnew.Dwgs_User, DISP_X, DISP_Y, DISP_X + DISP_W, DISP_Y + DISP_H)
    text(pcbnew.Dwgs_User, '3.5in ST7796S module 95 x 59 mm',
         DISP_X + DISP_W / 2, DISP_Y + DISP_H - 3.0, 1.5)
    text(pcbnew.F_SilkS, 'McDebugin console  bench board rev 0.3', W / 2, H - 2.5, 1.5)

    for layer, net in ((pcbnew.In1_Cu, 'GND'), (pcbnew.In2_Cu, '+3V3')):
        z = pcbnew.ZONE(board)
        z.SetLayer(layer)
        z.SetNet(nets[net])
        z.SetIsRuleArea(False)
        z.SetLocalClearance(mm(0.3))
        z.SetMinThickness(mm(0.2))
        ol = z.Outline()
        ol.NewOutline()
        for x, y in ((0.5, 0.5), (W - 0.5, 0.5), (W - 0.5, H - 0.5), (0.5, H - 0.5)):
            ol.Append(mm(X0 + x), mm(Y0 + y))
        board.Add(z)
    board.BuildConnectivity()
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())

    board.Save(OUT)
    print(f'{OUT}: {len(fps)} parts placed, board {W} x {H} mm')


if __name__ == '__main__':
    main()
