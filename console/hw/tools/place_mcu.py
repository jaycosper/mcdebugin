#!/usr/bin/env python3
"""Placement of the RP2350B area on console.kicad_pcb (rev 0.4), after tools/sync_pcb.py.

Record of how the MCU area was placed, like gen_pcb.py: rerunning it moves these parts back.
Everything else on the board keeps its position.

- U2 (RP2350B, QFN-80) where the STM32 was, under the display. Its sides face what they
  connect to: pins 1-20 (left) the display header and microSD, 21-40 (bottom) the keypad, LEDs,
  crystal and SWD, 41-60 (right) the probe and CC, 61-80 (top) the regulator, USB, QSPI and the
  pod link.
- Core regulator at pins 61-65 as in the Pico 2 / minimal-board layout: L1 straight above VREG_LX
  with its input capacitor (VREG_VIN) on the left and the DVDD capacitor on the right, both
  returning to VREG_PGND (pin 62); the VREG_AVDD filter (R3, C19) at the corner.
- QSPI flash U11 above pins 69-76, its CS/SD1/SD2 row facing the chip; R5 (0 ohm CS link), R6
  (DNF pull-up), R7 (BOOTSEL) beside it.
- Crystal Y1 below XIN/XOUT (pins 30/31), R4 in series with XOUT, the load capacitors beside it.
- A 100 nF capacitor straight out from every IOVDD / DVDD pin, supply pad towards the pin, with
  a 2 mm fan-out channel between it and the QFN.
- Nine GND vias (0.6/0.3 mm, 3 x 3, locked) in U2's exposed pad, the ground and heat path into
  the In1 plane. Unplugged via-in-pad: ask for plugged vias at order time if solder wicking under
  the QFN is a concern.
- USB header J8 and BOOTSEL (SW30) in the free strip right of the display, where they can be
  reached with the display fitted; USB series resistors at pins 66/67.
- LED resistors next to their LEDs (left of the display); the microSD supply capacitors (C30,
  C31) next to the card socket.

Run with KiCad 10's Python, from console/hw, board closed in the GUI:
    $K python3.11 tools/place_mcu.py
"""
import os
import sys

import pcbnew

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_pcb  # noqa: E402
from gen_pcb import Placer, pt  # noqa: E402

BOARD = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'console.kicad_pcb')
UX, UY = 61.0, 60.0                     # U2 centre, board mm

# QFN-80: pin n -> (x, y) of its pad relative to the centre, and the outward direction
def qfn_pad(n):
    s, i = divmod(n - 1, 20)
    d = -3.8 + 0.4 * i
    return [((-4.95, d), (-1, 0)), ((d, 4.95), (0, 1)),
            ((4.95, -d), (1, 0)), ((-d, -4.95), (0, -1))][s]


# Fixed parts: ref -> (x, y, rotation)
FIXED = {
    'U2': (UX, UY, 0),
    # regulator, above pins 61-65 (x = UX+3.8 .. UX+2.2)
    'L1': (UX + 4.5, UY - 7.15, 0),       # pad 1 (VREG_LX) at the left, near pin 63
    'C18': (UX + 2.3, UY - 7.3, 90),      # VREG_VIN 4.7u, +3V3 pad down towards pin 64
    'C20': (UX + 6.9, UY - 7.15, 0),      # DVDD 4.7u, right of L1 pad 2
    'C19': (UX + 6.9, UY - 4.6, 90),      # VREG_AVDD 4.7u
    'R3': (UX + 8.3, UY - 4.6, 90),       # 33 ohm from +3V3
    # QSPI flash above pins 70-75 (x = UX+0.2 .. UX-1.8)
    'U11': (UX - 2.6, UY - 13.6, 90),     # pins 1-4 (CS, SD1, SD2, GND) on the side facing U2
    'R5': (UX - 7.2, UY - 7.0, 0),        # CS link, QSPI_SS_N -> FLASH_CS_N
    'R7': (UX - 7.2, UY - 8.6, 0),        # 1k to BOOTSEL
    'R6': (UX - 7.2, UY - 10.2, 0),       # 10k pull-up, DNF
    'C23': (UX - 7.0, UY - 14.6, 90),     # flash VCC
    'C13': (UX + 0.6, UY - 7.2, 90),     # QSPI_IOVDD (pin 69), straight above it
    # USB series resistors at pins 66/67 (x = UX+1.8 / UX+1.4)
    'R13': (UX + 2.2, UY - 10.6, 0),
    'R14': (UX + 2.2, UY - 12.2, 0),
    # crystal below pins 30/31 (x = UX-0.2 / UX+0.2)
    'Y1': (UX - 0.4, UY + 10.0, 0),       # pad 1 XIN bottom-left, pad 3 XTAL_OUT top-right
    'R4': (UX + 2.9, UY + 7.4, 0),        # 1k XOUT -> XTAL_OUT
    'C21': (UX - 3.8, UY + 10.4, 90),     # XIN 15p
    'C22': (UX + 3.0, UY + 10.4, 90),     # XTAL_OUT 15p
    # bench parts right of the display
    'J8': (115.0, 48.0, 0),               # USB header, VBUS at the top
    'SW30': (114.5, 66.0, 0),             # BOOTSEL; RESET (SW2) stays right of the keypad
}

# Decoupling: capacitor -> U2 pin it serves (100n unless noted)
DECAP = {
    'C4': 5, 'C5': 15, 'C6': 24, 'C7': 29, 'C8': 41, 'C9': 50, 'C10': 60, 'C11': 59,
    'C12': 68, 'C14': 76,
    'C15': 10, 'C16': 32, 'C17': 51,      # DVDD
}
OUT = 3.6           # pad centre -> capacitor centre, mm: leaves a 2 mm channel between the QFN
                    # pads and the capacitors for the fan-out vias and tracks

# microSD supply capacitors (UI sheet; the first placement parked them by the STM32): next to
# the card socket's VDD pin
SD_CAPS = ('C30', 'C31')

# LED resistors right of their LEDs (LEDs at x = 7, rotated 90)
LED_R = {'R9': 'D3', 'R10': 'D4', 'R11': 'D5', 'R12': 'D6'}


def main():
    board = pcbnew.LoadBoard(BOARD)
    fps = {f.GetReference(): f for f in board.GetFootprints()}
    mine = set(FIXED) | {'R8'} | set(DECAP) | set(LED_R) | set(SD_CAPS)
    pl = Placer(board)
    gen_pcb.W, gen_pcb.H = 122.0, 236.0
    for r, f in fps.items():              # everything else is an obstacle
        if r not in mine:
            pl.boxes.append(pl.bbox(f))
    for r, (x, y, rot) in FIXED.items():
        pl.put(fps[r], x, y, rot)
    for r, d in LED_R.items():
        p = fps[d].GetPosition()
        pl.near(fps[r], pcbnew.ToMM(p.x) - gen_pcb.X0 + 3.6, pcbnew.ToMM(p.y) - gen_pcb.Y0,
                rots=(90.0,))
    vdd = fps['J6'].FindPadByNumber('4').GetPosition()
    for r in SD_CAPS:
        pl.near(fps[r], pcbnew.ToMM(vdd.x) - gen_pcb.X0, pcbnew.ToMM(vdd.y) - gen_pcb.Y0)
    (px, py), _ = qfn_pad(23)            # BTN_USER pull-up below its pin
    pl.near(fps['R8'], UX + px, UY + py + 3.5, rots=(90.0,))
    for r, n in DECAP.items():
        (px, py), (dx, dy) = qfn_pad(n)
        rot = {(-1, 0): 180.0, (1, 0): 0.0, (0, -1): 90.0, (0, 1): 270.0}[(dx, dy)]
        pl.near(fps[r], UX + px + dx * OUT, UY + py + dy * OUT, rots=(rot,))
    # thermal / ground vias in the exposed pad (pad 81)
    ep = fps['U2'].FindPadByNumber('81')
    gnd = ep.GetNet()
    old = [t for t in board.GetTracks()   # earlier copies of these vias, removed at the end
           if t.GetClass() == 'PCB_VIA' and t.IsLocked() and t.GetNetname() == 'GND' and
           abs(pcbnew.ToMM(t.GetPosition().x) - gen_pcb.X0 - UX) < 1.5 and
           abs(pcbnew.ToMM(t.GetPosition().y) - gen_pcb.Y0 - UY) < 1.5]
    for i in (-1, 0, 1):
        for j in (-1, 0, 1):
            v = pcbnew.PCB_VIA(board)
            v.SetPosition(pt(UX + 1.1 * i, UY + 1.1 * j))
            v.SetWidth(pcbnew.FromMM(0.6))
            v.SetDrill(pcbnew.FromMM(0.3))
            v.SetNet(gnd)
            v.SetLocked(True)
            board.Add(v)
    # value text off the fab layer clutter: hide the values of the small parts
    for r in mine:
        if r[0] in 'CRL':
            fps[r].Value().SetVisible(False)
    report = []
    for r in sorted(mine, key=lambda r: (r[0], int(''.join(c for c in r if c.isdigit())))):
        p = fps[r].GetPosition()
        report.append(f'{r:5s} {pcbnew.ToMM(p.x) - gen_pcb.X0:7.2f} '
                      f'{pcbnew.ToMM(p.y) - gen_pcb.Y0:7.2f} {fps[r].GetOrientationDegrees():5.0f}')
    # last: KiCad 10.0.7's Python binding loses item types after a Remove()
    for t in old:
        board.Remove(t)
    board.Save(BOARD)
    print('\n'.join(report))

if __name__ == '__main__':
    main()
