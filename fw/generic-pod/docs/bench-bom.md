# Bench parts: link test and prototype pod (EK-10M08E144)

Parts to test the link between the STM32 handheld (Nucleo-F429ZI, `mcdebugin-stm32`) and the
EK-10M08E144 dev kit, and to build a prototype pod. Every part is hand-solderable: through-hole, SOT-23,
or SOIC on a SOIC-to-DIP adapter. There are no BGA, DFN or QFN parts. Import `bench-bom.csv` into
DigiKey's or Mouser's BOM tool for live stock and prices. Stock below is from 2026-12-05 search
snapshots, not live pages.

## How the pieces fit

- **The dev kit stands in for the pod's FPGA.** The real pod FPGA (10M16SAU169, BGA) can't be hand
  soldered, so the prototype is the kit plus a translator board on perfboard. The kit also replaces
  the pod's oscillator, its 3.3 V/2.5 V regulators and the JTAG parts.
- **The kit can't do LVDS.** It powers every I/O bank from one 3.3 V rail, and MAX 10 LVDS needs
  2.5 V. The kit's link is therefore a 3.3 V UART on its Arduino header: D0 = RX (pin 74), D1 = TX
  (pin 75); see `docs/pod-link-protocol.md` §7.
- **Step 1, direct wiring (section A):** Nucleo D1 → kit D0, kit D1 → Nucleo D0, plus GND, on
  short jumpers. This tests the protocol end to end.
- **Step 2, LVDS (section B):** an SN65LVDS180 on each side, the part the handheld design already
  uses (`handheld/docs/hw-spec.md`), with a Cat5e cable between them. This tests the transceiver,
  termination and cable. The pod's native LVDS receivers can only be tested on the real pod board.
- **Prototype pod (section C):** the five SN74LVC245A and the 74LVC1T45 as designed
  (`pod-hardware.md`), on perfboard. The board connects to the kit's two 2x20 GPIO headers (J8/J9,
  unpopulated on the kit, so solder headers in) and to the Arduino header. It plugs into the target's
  Z80 socket through a short ribbon with a DIP-40 plug.
  - Pin count: 49 kit pins needed (38 target + 11 controls); 40 GPIO + 12 free Arduino I/O = 52.
  - The kit's target-supply reading can use Arduino A0, which the kit already scales 5 V → 2.5 V. So no
    divider is needed.
  - **Still needed:** the J8/J9-to-FPGA pin map is only in the kit schematic (not the user guide).
    It is required for the prototype's pin file.

## A. Step 1: direct 3.3 V link

| Qty | Part | Notes |
|-----|------|-------|
| 1 pack | Male-to-male jumper wires, 0.1" (e.g. Adafruit 758) | Nucleo Zio and kit Arduino headers are both female |
| 2 | 33 Ω ¼ W resistor (Yageo MFR-25FBF52-33R) | Optional series damping at each TX |

## B. Step 2: LVDS link

| Qty | Part | Package | Notes |
|-----|------|---------|-------|
| 3 | TI SN65LVDS180D | SOIC-14 | Handheld, kit side, spare. Kit side: DE tied high, RE tied low |
| 3 | Chip Quik PA0003 | SOIC-14 → DIP-14 adapter | |
| 6 | 100 Ω 1 % ¼ W (Yageo MFR-25FBF52-100R) | through hole | Across each receiver input (A–B), at the receiver |
| 4 | 10 kΩ ¼ W (Yageo MFR-25FBF52-10K) | through hole | Handheld RE pull-up and DE pull-down (`hw-spec.md` §1.5) |
| 6 | 100 nF ceramic, radial (KEMET C320C104K5R5TA) | through hole | VCC decoupling |
| 2 | 1 µF ceramic, radial (KEMET C330C105K5R5TA) | through hole | |
| 2 | RJ45 breakout board + jack (SparkFun BOB-00716 + PRT-00643) | through hole | Cable ends |
| 1 | Cat5e patch cable, 1 m | – | 100 Ω twisted pairs; one pair per direction |

## C. Prototype pod: translators and target interface

| Qty | Part | Package | Notes |
|-----|------|---------|-------|
| 6 | TI SN74LVC245ADWR (Mouser: SN74LVC245ADW, tube) | SOIC-20 | U2–U6 + 1 spare |
| 6 | Chip Quik PA0008 | SOIC-20 → DIP-20 adapter | |
| 2 | TI SN74LVC1T45DBVR | SOT-23-6 | U7 (CLK) + spare |
| 2 | Chip Quik PA0085 | SOT-23-6 → DIP-6 adapter | |
| 2 | Microchip MCP1700-3302E/TO | TO-92 | VXL 3.3 V from the target +5 V (instead of the SOT-23 TLV70033) |
| 50 | 33 Ω ¼ W (Yageo MFR-25FBF52-33R) | through hole | Series, target side (38 used) |
| 2 | Bourns 4609X-101-103LF | SIP-9, 8 × 10 kΩ bussed | D0–D7 pull-ups to target +5 V |
| 2 | Bourns 4606X-101-473LF | SIP-6, 5 × 47 kΩ bussed | /WAIT /INT /NMI /BUSREQ /RESET pull-ups |
| 10 | 10 kΩ ¼ W | through hole | OE_n pull-ups to VXL (5), CLK DIR pull-down, spares |
| 2 | 1 kΩ ¼ W | through hole | VXL bleeder |
| 15 | 100 nF ceramic, radial (KEMET C320C104K5R5TA) | through hole | One per IC and spares |
| 4 | 1 µF ceramic, radial (KEMET C330C105K5R5TA) | through hole | MCP1700 input/output |
| 2 | 10 µF, radial | through hole | Target +5 V and VXL bulk |
| 2 | Adam Tech FDP-40-T | DIP-40 IDC plug, 0.600" rows | Into the target's Z80 socket (FTR-40-T is the wrong one: 0.100" rows) |
| 1 | 3M 89140-0101 (or any 2x20 IDC socket) | IDC | Other end of the DIP ribbon, onto the translator board |
| 1 ft | 40-conductor 0.050" ribbon (3M 3365/40) | – | Keep under 15 cm: only one ground (DIP pin 29) in 40 wires |
| 4 | Sullins SBH11-PBPC-D20-ST-BK | 2x20 shrouded header | Kit J8/J9 (2) and the translator board (2) |
| 2 | 2x20 IDC ribbon cable, 6–12 in (e.g. Adafruit 1988) | – | Kit J8/J9 to the translator board |
| 1 | Perfboard, ~10 x 15 cm | – | |

## Ordering

**Order from DigiKey (one cart).** It lists the Chip Quik adapters and the Adam Tech DIP plug, which
did not turn up at Mouser. The main ICs were in stock there on 2026-12-05. The Bourns SIPs, the
Sullins 2x20 header and the Adafruit cable were not confirmed at either; the BOM-tool import will show
them:

| Part | DigiKey (snapshot) | Mouser (snapshot) |
|------|--------------------|-------------------|
| SN74LVC245ADWR | 6,001, $0.78 (one regional page showed backorder) | ADWR not found; SN74LVC245ADW (tube, same part) ~23,000, $1.30 |
| SN65LVDS180D | ~1,485, $4.80 (DR reel: 4,863, $3.63) | 283–2,890 (regional), ~$4.52–4.80 |
| SN74LVC1T45DBVR | ~45,000 | listed (595-SN74LVC1T45DBVR), count not found |
| MCP1700-3302E/TO | 3,379, $0.50 | ~9,700–14,000 (aggregator) |
| Chip Quik PA0008 | 316, $4.69 | not found |
| Bourns 4609X / 4606X SIPs | not confirmed | not confirmed |

If DigiKey shows the SN74LVC245ADWR on backorder, buy the SN74LVC245ADW (tube) from Mouser. The
passives, headers and cables are commodity parts; substitute freely.
