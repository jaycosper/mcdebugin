# Bench parts: link test and prototype pod (Efinix T20F256C-DK)

Parts to test the link between the STM32 handheld (Nucleo-F429ZI, `mcdebugin-stm32`) and the
Efinix **Trion T20 BGA256 Development Kit (T20F256C-DK)**, and to build a prototype pod. Every part
is hand-solderable: through-hole, SOT-23, or SOIC on a SOIC-to-DIP adapter. There are no BGA, DFN
or QFN parts. Import `bench-bom.csv` into DigiKey's or Mouser's BOM tool for live stock and prices.
Stock below is from 2026-12-05 search snapshots, not live pages.

Kit facts are from the Efinix *Trion T20 BGA256 Development Kit User Guide*, T20F256-DK-UG v1.9
(January 2025). The earlier version of this list, for the MAX 10 EK-10M08E144, is in git
(3c1ad20); that kit still works for the 3.3 V UART link test (`docs/pod-link-protocol.md` §7).

## How the pieces fit

- **The kit stands in for the pod's FPGA.** It has a T20F256C (same Trion family and logic as the
  pod's T13F169I4, bigger package), an FT2232H for USB programming (no separate cable), a 32 Mbit
  SPI flash, and 50 MHz and 74.25 MHz oscillators. It replaces the pod's oscillator, regulators,
  SPI flash and programming parts. It doesn't test the T13F169 pin plan.
- **Kit headers** (user guide Table 1):
  - **H2**, 36 pins, banks 1D/1E: 31 GPIO; VCCIO set by a shunt on H8.
  - **H4**, 36 pins, banks 1B/1C: 31 GPIO; VCCIO set by a shunt on H7.
  - **H3**, 32 pins, bank 3, fixed 3.3 V: 8 of its pins are shared with user LEDs D3–D10 (guide
    Appendix 1).
  - **CON3**, 34 pins: 13 LVDS RX pairs plus the RX clock pair. **CON4**, 34 pins: LVDS TX pairs.
    These pins can also be 3.3 V GPIO.
  - **J1**: 5 V output, available only with the 5 V jack (CON1) in use.
  - H7/H8 ship with the 3.3 V shunt (pins 5–6). **Check that it is on both before connecting the
    translators.**
- **The link can now be real LVDS on the FPGA side.** The kit's CON3/CON4 are true LVDS, with
  on-chip 100 Ω receive termination, so no kit-side SN65LVDS180 is needed. Use the same LVDS
  resources as the T13 pin plan (`efinix/pins_t13f169.csv`):
  - link RX: `GPIOB_RXP12/RXN12`, CON3 pins 9/7;
  - probe: `GPIOB_RXP10/RXN10`, CON3 pins 19/17;
  - link TX: `GPIOB_TXP09/TXN09`, CON4 pins 23/21.

  The pin numbers are from the guide's tables 2 and 3, which have some wrong "channel" labels. Go by
  the pin names.
- **Step 1, direct 3.3 V link (section A):** Nucleo UART to two bank-3 GPIO on H3 (3.3 V fixed),
  for example `GPIOR_110` (H3.11) and `GPIOR_111` (H3.12), plus GND. This tests the protocol end to
  end before any LVDS.
- **Step 2, LVDS (section B):** an SN65LVDS180 on the handheld side only, with a Cat5e cable to the
  kit's CON3/CON4 through an RJ45 breakout. The kit side runs the same LVDS blocks as the real pod.
  **Option (section B2):** a full-featured USB-C cable on 24-pin USB-C breakouts instead of RJ45.
- **Prototype pod (section C):** the five SN74LVC245A and the 74LVC1T45 as designed
  (`pod-hardware.md`), on perfboard. The board connects to the kit's H4 and H2 with two 36-way
  ribbons and plugs into the target's Z80 socket through a short ribbon with a DIP-40 plug.
  - Pin count: 50 kit pins needed (38 target + 11 translator controls + the power comparator). H4
    and H2 give 62.
  - Suggested split:
    - H4 (31): A0–A15, D0–D7, /M1 /MREQ /IORQ /RD /WR /RFSH /HALT;
    - H2: /BUSACK, CLK, /WAIT /INT /NMI /BUSREQ /RESET, DIR ×5, OE_n ×5, CLK DIR, power good; 11 spare.
  - Keep `GPIOL_74` (H2.3, the PLL input) free. `GPIOL_69`/`GPIOL_70` (H2.8/H2.7) are CBSEL
    straps, as on the T13: use them only for translator-buffered inputs.
- **Target power:** Trion has no ADC, so a comparator replaces the MAX 10 ADC, as in
  `efinix/src/top_efx.sv`. Its output goes high when target +5 V is above about 4.5 V. Run the
  comparator from the kit's 3.3 V (H3 pin 1 or 2):
  - push-pull output, so an unpowered target reads low;
  - TL431 reference;
  - divider: 8.06 kΩ (target +5 V to the + input), 10 kΩ (+ input to GND).

  `top_efx` requires 10 ms of high before it reports power good, so hysteresis is optional (1 MΩ
  from the output to the + input).
- **Power:** USB alone (500 mA) should cover the FPGA and the comparator; the translators run from
  the target. The kit ships without a DC adapter. Add a 5 V supply for CON1 only if needed; get the
  jack size from the kit schematic.

## A. Step 1: direct 3.3 V link

| Qty | Part | Notes |
|-----|------|-------|
| 1 pack | Male-to-male jumper wires, 0.1" (e.g. Adafruit 758) | For female headers (Nucleo Zio) |
| 1 pack | Female-to-female and female-to-male jumper wires, 0.1" | For the kit's pin headers (pitch to confirm) |
| 2 | 33 Ω ¼ W resistor (Yageo MFR-25FBF52-33R) | Optional series damping at each TX |

## B. Step 2: LVDS link

| Qty | Part | Package | Notes |
|-----|------|---------|-------|
| 2 | TI SN65LVDS180D | SOIC-14 | Handheld side + spare (kit side uses the FPGA's own LVDS) |
| 2 | Chip Quik PA0003 | SOIC-14 → DIP-14 adapter | |
| 4 | 100 Ω 1 % ¼ W (Yageo MFR-25FBF52-100R) | through hole | Handheld receiver A–B + spares (kit RX is terminated on chip) |
| 4 | 10 kΩ ¼ W (Yageo MFR-25FBF52-10K) | through hole | Handheld RE pull-up and DE pull-down (`hw-spec.md` §1.5) |
| 4 | 100 nF ceramic, radial (KEMET C320C104K5R5TA) | through hole | VCC decoupling |
| 2 | 1 µF ceramic, radial (KEMET C330C105K5R5TA) | through hole | |
| 2 | RJ45 breakout board + jack (SparkFun BOB-00716 + PRT-00643) | through hole | Cable ends; kit end wired to CON3/CON4 with short jumpers |
| 1 | Cat5e patch cable, 1 m | – | 100 Ω twisted pairs: link RX, link TX, probe |

## B2. Option: USB-C cable instead of Cat5e

A candidate for the product cable (`pod-hardware.md` decision 10): much smaller than RJ45, shielded,
and an off-the-shelf cable. Same electronics as section B; only the cable ends change. Use it in
place of the RJ45 breakouts and the Cat5e cable.

| Qty | Part | Package | Notes |
|-----|------|---------|-------|
| 2–4 | USB-C **female** breakout, all 24 pins on 2.54 mm headers (generic, Amazon/eBay; e.g. QIANRENON "USB C 3.1 female test board, full featured, dual row 2.54 mm", naughtystarts "24 pin full pins" male + female) | through hole | One per cable end, plus spares (the cheap connectors are often poorly soldered). Not stocked by DigiKey/Mouser |
| 1 | USB-C to USB-C cable, **full-featured, passive**, ≤ 1 m ("USB 3.2 Gen 2 10 Gbps" or "USB4 / Thunderbolt 4 passive") | – | **Not a charging cable:** USB 2.0-only C cables have no SuperSpeed pairs |
| 1 | USB-C male + female pass-through test board (optional) | through hole | In-line scope point on the cable |
| 2 | 5.1 kΩ ¼ W | through hole | Optional: Rd on the kit end's CC1/CC2, to try pod detection (product scheme) |
| 2 | 100 Ω 1 % ¼ W (from section B) | through hole | Across the unused SuperSpeed receive pair at each end |

**Check before buying** (none of these listings has a datasheet; go by the photos and silkscreen):
- the four SuperSpeed pairs reach header pins: TX1± (A2/A3), RX1± (B11/B10), TX2± (B2/B3),
  RX2± (A11/A10). Some "24-pin" boards break out only the USB 2.0 pins (SparkFun BOB-15100,
  Pololu usb07a and the Adafruit boards are USB 2.0-only);
- CC1 and CC2 are separate pins, with **no resistors fitted** (power-adapter boards often carry
  5.1 kΩ Rd; wrong for the handheld end);
- both D+/D− rows (A6/A7 and B6/B7) are on the headers. Tie A6 to B6 and A7 to B7 on each board.

**Pair use.** Chosen so that cable orientation (either plug, either way up) doesn't matter. A flip
swaps the SuperSpeed pairs, but a TX pair always lands on an RX pair at the other end, and D+/D−
doesn't move:

| Signal | USB-C pins | Kit end | Handheld end |
|--------|-----------|---------|--------------|
| Link, handheld → pod | D+ (A6+B6), D− (A7+B7) | CON3.9 (+) / CON3.7 (−), link RX | SN65LVDS180 driver Y (+) / Z (−) |
| Link, pod → handheld | kit TX1± (A2/A3) and TX2± (B2/B3); handheld RX1± (B11/B10) | CON4.23 (+) / CON4.21 (−) on TX1 | SN65LVDS180 receiver A (+) / B (−), 100 Ω across; 100 Ω across RX2± |
| Probe, handheld → pod | handheld TX1± and TX2±; kit RX1± (B11/B10) | CON3.19 (+) / CON3.17 (−); 100 Ω across RX2± | two drivers (probe front end, `hw-spec.md` §1.7), not built yet |
| GND | A1, A12, B1, B12 | kit GND | Nucleo GND |
| +5 V | VBUS (A4, A9, B4, B9) | **not connected on the bench** (both boards have their own power) | not connected |
| CC | A5 (CC1), B5 (CC2) | optional 5.1 kΩ to GND each | optional Rp; unconnected otherwise |

**Bench limit:** `top_efx` has one link TX (TX1). Until a second, identical TX output drives TX2,
the pod → handheld direction works in half of the cable orientations: if the handheld gets no
reply, turn one plug over. Everything else is orientation-proof as wired above.

What the product version would add (`pod-hardware.md` decision 10 option): handheld Rp and pod Rd on
CC, so the handheld turns on cable +5 V only when it sees a pod (pod detect, and no +5 V into a
laptop or charger), a second pod LVDS TX, the second handheld probe driver, and low-capacitance ESD
arrays at both connectors.

## C. Prototype pod: translators and target interface

| Qty | Part | Package | Notes |
|-----|------|---------|-------|
| 6 | TI SN74LVC245ADWR (Mouser: SN74LVC245ADW, tube) | SOIC-20 | U2–U6 + 1 spare |
| 6 | Chip Quik PA0008 | SOIC-20 → DIP-20 adapter | |
| 2 | TI SN74LVC1T45DBVR | SOT-23-6 | U7 (CLK) + spare |
| 2 | Chip Quik PA0085 | SOT-23-6 → DIP-6 adapter | |
| 2 | Microchip MCP1700-3302E/TO | TO-92 | VXL 3.3 V from the target +5 V |
| 50 | 33 Ω ¼ W (Yageo MFR-25FBF52-33R) | through hole | Series, target side (38 used) |
| 2 | Bourns 4609X-101-103LF | SIP-9, 8 × 10 kΩ bussed | D0–D7 pull-ups to target +5 V |
| 2 | Bourns 4606X-101-473LF | SIP-6, 5 × 47 kΩ bussed | /WAIT /INT /NMI /BUSREQ /RESET pull-ups |
| 10 | 10 kΩ ¼ W | through hole | OE_n pull-ups to VXL (5), CLK DIR pull-down, comparator divider, spares |
| 2 | 1 kΩ ¼ W | through hole | VXL bleeder |
| 2 | Microchip MCP6541-I/P | DIP-8 | Target-power comparator (push-pull, rail-to-rail in) + spare |
| 2 | TI TL431ACLP | TO-92 | 2.495 V comparator reference + spare |
| 4 | 8.06 kΩ 1 % ¼ W (Yageo MFR-25FBF52-8K06) | through hole | Comparator divider (4.5 V threshold) |
| 2 | 330 Ω ¼ W (Yageo MFR-25FBF52-330R) | through hole | TL431 bias from 3.3 V |
| 2 | 1 MΩ ¼ W (Yageo MFR-25FBF52-1M) | through hole | Optional comparator hysteresis |
| 17 | 100 nF ceramic, radial (KEMET C320C104K5R5TA) | through hole | One per IC and spares |
| 4 | 1 µF ceramic, radial (KEMET C330C105K5R5TA) | through hole | MCP1700 input/output |
| 2 | 10 µF, radial | through hole | Target +5 V and VXL bulk |
| 2 | Adam Tech FDP-40-T | DIP-40 IDC plug, 0.600" rows | Into the target's Z80 socket (FTR-40-T is the wrong one: 0.100" rows) |
| 1 | 3M 89140-0101 (2x20 IDC socket) | IDC | Other end of the DIP ribbon, onto the translator board |
| 1 | Sullins SBH11-PBPC-D20-ST-BK | 2x20 shrouded header | Translator board end of the DIP ribbon |
| 4 | 3M 89136-0101 (2x18 IDC socket, 0.1") * | IDC | Both ends of the two kit ribbons (H4, H2) |
| 2 | Sullins SBH11-PBPC-D18-ST-BK (2x18 shrouded header) * | through hole | Translator board end of the kit ribbons |
| 2 ft | 40-conductor 0.050" ribbon (3M 3365/40) | – | Peel to 36 ways for the kit ribbons; all ribbons under 15 cm |
| 1 | Perfboard, ~10 x 15 cm | – | |

\* **The guide gives no header pitch.** Before ordering the 2x18 parts, confirm on the board (or
in the kit schematic) that H2/H4 are 0.1" male pin headers. If they aren't, use jumper wires.
Grounds: H4 has three GND pins (34–36) and H2 two (35–36) for 31 signals each, so keep the kit
ribbons short.

## D. The kit and the pod FPGA

| Qty | Part | Notes |
|-----|------|-------|
| 1 | Efinix T20F256C-DK (Trion T20 BGA256 Development Kit) | Future Electronics ~$186, 20-week factory lead on 2026-12-05; check DigiKey (regional prices varied) and Mouser |
| 5 | Efinix T13F169I4 | Pod FPGA, for the real board; ~$9.98 at DigiKey, ~10k in stock (snapshot). Not needed for the bench |

## Ordering

**Order from DigiKey (one cart).** It lists the Chip Quik adapters and the Adam Tech DIP plug, which
did not turn up at Mouser. The main ICs were in stock there on 2026-12-05. These weren't confirmed
at either distributor: the Bourns SIPs, the Sullins headers, the 3M 89136-0101 (DigiKey showed an
8–12 week lead), the MCP6541-I/P and the TL431ACLP. The BOM-tool import will show their status.

| Part | DigiKey (snapshot) | Mouser (snapshot) |
|------|--------------------|-------------------|
| SN74LVC245ADWR | 6,001, $0.78 (one regional page showed backorder) | ADWR not found; SN74LVC245ADW (tube, same part) ~23,000, $1.30 |
| SN65LVDS180D | ~1,485, $4.80 (DR reel: 4,863, $3.63) | 283–2,890 (regional), ~$4.52–4.80 |
| SN74LVC1T45DBVR | ~45,000 | listed (595-SN74LVC1T45DBVR), count not found |
| MCP1700-3302E/TO | 3,379, $0.50 | ~9,700–14,000 (aggregator) |
| Chip Quik PA0008 | 316, $4.69 | not found |
| T13F169I4 | ~10k, $9.98 | not checked |

If DigiKey shows the SN74LVC245ADWR on backorder, buy the SN74LVC245ADW (tube) from Mouser. The
passives, headers and cables are commodity parts; substitute freely.

**Kit pin file:** `efinix/run.sh --board t20dk` builds `top_efx` for the kit with the split above;
`efinix/pins_t20f256_dk.csv` lists every signal with its kit header pin (the wiring list for the
prototype board), and `efinix/README.md` has the details.
