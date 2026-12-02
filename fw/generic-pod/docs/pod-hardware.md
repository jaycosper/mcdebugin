# Pod board hardware

Board-level decisions and parts for the Z80 pod: an FPGA between the rows of a 40-pin DIP plug, level
translators to the target, and a cable to the handheld. FPGA ball assignment: `pod-pinout.md`. Requirements:
`requirements.md` §5 (pod), §6 (link), §9 (open items). This is a first pass; **open issues are at the end**
and some of them change parts.

## Block diagram

```
 cable (10 conductors, from the handheld)                         target CPU socket (DIP-40)
 +5V, GND --> U7 LDO 3.3 V --+--> FPGA VCC_ONE, VCCA, VCCIO 1A/1B/2/5/6/8, translators' A side
                             +--> U8 LDO 2.5 V --> FPGA VCCIO 3 (LVDS)
 link RX pair  --100R--> FPGA bank 3 (LVDS in)
 link TX pair  <-------- FPGA bank 3 (true LVDS out)            +5 V (pin 11) --> translators' B side
 probe pair    --100R--> FPGA bank 3 (LVDS in)                                --> divider --> ANAIN1
                                                                GND (pin 29) --- pod GND
 Y1 50 MHz --> FPGA CLK1p --> PLL (125 MHz sys_clk)
                                         FPGA 3.3 V <==> U2..U6 74LVC8T245 <==> 33R <==> DIP pins
```

## Decisions

1. **FPGA: 10M08SAM153C8G.** 8 x 8 mm, the largest MAX 10 in that package (requirements §9 item 14), single 3.3 V
   supply, configuration from internal flash (no configuration device). The SA variant adds the ADC, which is
   needed to report the target voltage (§5). The SC variant has the same user I/O balls if the ADC is dropped.
2. **Level translation: five 74LVC8T245** (U2–U6), dual supply. A side at 3.3 V from the pod, B side from the
   target's +5 V (DIP pin 11). One DIR and one OE_n per translator from the FPGA:

   | Ref | Signals | DIP pins | Normal direction |
   |-----|---------|----------|------------------|
   | U2 | D0–D7 | 7–10, 12–15 | Both, switched every cycle |
   | U3 | A0–A7 | 30–37 | Pod → target |
   | U4 | A8–A15 | 38–40, 1–5 | Pod → target |
   | U5 | `/M1` `/MREQ` `/IORQ` `/RD` `/WR` `/RFSH` `/HALT` `/BUSACK` | 18–23, 27, 28 | Pod → target |
   | U6 | CLK `/WAIT` `/INT` `/NMI` `/BUSREQ` `/RESET` | 6, 16, 17, 24–26 | Target → pod |

   - Every group can be turned around, so the pod can read or drive any pin (pin-state capture, pin short test,
     driving CLK when the target has none, §9 item 12).
   - Group OE_n gives Hi-Z per group: data bus between cycles (§5), and address/control on `/BUSACK`.
   - With the target unpowered, VCCB = 0 and the 8T245 holds its outputs in Hi-Z, so the pod cannot back-power the
     target (§5) whatever the FPGA does. With the pod unpowered, VCCA = 0 does the same.
   - Each OE_n has a 10 kΩ pull-up to 3.3 V, so all translators stay off until the FPGA is configured.
   - U6's two spare channels: A and B pins each pulled to GND (10 kΩ), DIR held at B → A.
3. **Series resistors, 33 Ω, on every B-side line** (4-element arrays). 74LVC edges are around 1–2 ns into
   unterminated 1980s backplane traces; the resistors damp ringing (a ringing CLK or `/WR` is a false edge) and
   limit current if the pod and a target driver fight. Fitted by default; can be replaced by 0 Ω.
4. **Pull-ups on the target side:** 10 kΩ on D0–D7 (a read from empty space returns 0xFF instead of a floating
   input), 47 kΩ on `/WAIT` `/INT` `/NMI` `/BUSREQ` `/RESET`. They go to the target's +5 V, so they don't
   back-power it either. Most boards already have their own pull-ups on the inputs; 47 kΩ in parallel is harmless.
5. **Power: always from the cable.** The handheld supplies +5 V; U7 (3.3 V, 1 A LDO) feeds the FPGA and the
   translators' A side, and U8 (2.5 V) feeds bank 3. The target's +5 V only powers the translators' B side and is
   measured through a divider (20 kΩ / 10 kΩ: 5.5 V → 1.83 V) into ANAIN1. The pod never connects its own supply to
   DIP pin 11.
6. **Clock: 50 MHz 3.3 V CMOS oscillator** into CLK1p (ball K4), the same input frequency as the dev kit, so
   `main_pll` (×5/2 → 125 MHz) is shared.
7. **Link and probe: FPGA LVDS, no transceivers** (§6). Bank 3 has the only true LVDS transmitters and needs
   VCCIO 2.5 V. MAX 10 has no on-chip LVDS termination: 100 Ω across each receive pair at the FPGA. **No
   fail-safe bias:** the pod is powered by the same cable, so the pod receiver is never live while the cable is
   unplugged. The handheld must keep its LVDS drivers enabled whenever it powers the pod (closes the pod side of
   §9 item 1).
8. **Cable connector (proposed): 10-pin JST GH (1.25 mm, latching),** 1 m cable. Pairs adjacent, separated by
   grounds:

   | Pin | Signal | Pin | Signal |
   |-----|--------|-----|--------|
   | 1 | +5 V | 6 | Link TX+ (pod → handheld) |
   | 2 | GND | 7 | Link TX− |
   | 3 | Link RX+ (handheld → pod) | 8 | GND |
   | 4 | Link RX− | 9 | Probe+ |
   | 5 | GND | 10 | Probe− |

9. **JTAG: Tag-Connect TC2050 footprint** (no part on the board). JTAG pins stay dedicated (JTAG pin sharing
   off). Pull-ups per the MAX 10 pin connection guidelines: TMS and TDI 10 kΩ up, TCK 1 kΩ down; nCONFIG,
   nSTATUS and CONF_DONE 10 kΩ up; CONFIG_SEL 10 kΩ down.
10. **One status LED** (ball B11, active low).

## BOM

| Ref | Qty | Part | Package | Notes |
|-----|-----|------|---------|-------|
| U1 | 1 | Intel MAX 10 10M08SAM153C8G | MBGA-153, 8 x 8 mm, 0.5 mm | FPGA |
| U2–U6 | 5 | TI SN74LVC8T245RHLR | VQFN-24, 5.5 x 3.5 mm | Translators; PW (TSSOP-24) if space allows |
| U7 | 1 | TI TLV75733PDBVR | SOT-23-5 | 3.3 V 1 A LDO |
| U8 | 1 | TI TLV70025DDCR | SOT-23-5 | 2.5 V 200 mA LDO, bank 3 only |
| Y1 | 1 | 50 MHz 3.3 V CMOS oscillator (e.g. SiTime SiT8008) | 2.0 x 1.6 mm | |
| J1 | 1 | JST SM10B-GHS-TB | GH 10-pin, right angle | Cable; see open issue 6 |
| J2 | – | Tag-Connect TC2050-IDC-NL footprint | – | JTAG, no part |
| P1 | 2 | 1 x 20 machined-pin male strip, 2.54 mm | through hole | DIP-40 plug, rows 15.24 mm apart |
| RN1–RN10 | 10 | 33 Ω x 4 array | 0402 x 4 | Series, B side (38 of 40 used) |
| RN11–RN12 | 2 | 10 kΩ x 4 array | 0402 x 4 | D0–D7 pull-ups to target +5 V |
| RN13–RN14 | 2 | 47 kΩ x 4 array | 0402 x 4 | CPU-input pull-ups (5 used) |
| R | 2 | 100 Ω 1 % | 0402 | LVDS receive termination |
| R | 13 | 10 kΩ | 0402 | OE_n x 5, U6 spare channels x 4, nCONFIG, nSTATUS, CONF_DONE, CONFIG_SEL |
| R | 2 | 10 kΩ | 0402 | TMS, TDI |
| R | 2 | 1 kΩ | 0402 | TCK pull-down, LED |
| R | 2 | 20 kΩ, 10 kΩ 1 % | 0402 | Target +5 V divider |
| D1 | 1 | LED | 0603 | Status |
| FB1 | 1 | Ferrite bead, 600 Ω @ 100 MHz | 0402 | VCCA (PLL/ADC supply) filter |
| C | ~32 | 100 nF X7R | 0201/0402 | 20 at the FPGA (one per supply ball), 2 per translator, oscillator, divider |
| C | 4 | 1 µF X7R | 0402 | LDO inputs and outputs |
| C | 4 | 10 µF X5R | 0603 | Cable +5 V, 3.3 V, 2.5 V, target +5 V (translators' B side) |

About 85 parts, 7 ICs.

## Placement notes

- The FPGA sits centred between the DIP rows, unrotated (`pod-pinout.md`). Between the rows there are about
  13.5 mm of usable width and about 18 mm above and below the FPGA.
- Translators go next to their DIP pins: U4 (A8–A15) at the pin 1/40 end; U3 (A0–A7) beside it toward pins
  30–37; U2 (D0–D7) toward pins 7–15; U5 and U6 at the pin 20/21 end, with the cable connector, LDOs and LVDS
  resistors.
- U6 carries CLK (pin 6) from the far end of the board. Keep that trace short and away from the data bus, or see
  open issue 4.

## Open issues

1. **74LVC8T245 input thresholds don't meet TTL levels (needs a decision).** With VCCB = 5 V, the 8T245's B-side
   inputs need **VIH ≥ 0.7 x VCCB = 3.5 V** (CMOS thresholds). A 1980s Z80 board drives the data bus and
   `/WAIT` from LS-TTL, ROMs and RAMs, guaranteed only to **VOH ≥ 2.4–2.7 V** (typically ~3.4 V). The Z80 itself
   reads them with TTL thresholds (VIH 2.0 V). Through an 8T245, reads would be marginal or wrong, temperature-
   and part-dependent. That is the worst failure for a troubleshooter: it would report faults that aren't there.
   - **Option A (recommended): SN74LVC245A, single 3.3 V supply.** Its inputs are 5 V tolerant with TTL
     thresholds (VIH 2.0 V). Its 3.3 V outputs are valid TTL highs, and that is all a target built for an NMOS Z80
     can rely on, because the Z80 only guarantees VOH 2.4 V. Same DIR/OE_n per 8 bits, so **the FPGA pinout doesn't
     change**; 20-pin package instead of 24. It has Ioff (safe when the pod is unpowered), but it is powered by
     the pod, so it does **not** go Hi-Z by itself when the target is unpowered. The FPGA must hold OE_n high
     until the target +5 V reads good, and drop it again if the target loses power (a firmware rule, plus the
     OE_n pull-ups during configuration).
   - **Option B: keep the 74LVC8T245, but only for CLK** (a 74LVC1T45, 1 bit, VCCB from the target). The Z80's
     CLK input needs VIH ≥ VCC − 0.6 V, so the target's clock swings to nearly 5 V and reads fine with CMOS
     thresholds. Driving CLK (§9 item 12) also needs a full 5 V swing for Z80 peripherals (CTC/PIO/SIO), which a
     3.3 V part can't give. This combines with option A: LVC245A for the bus, 1T45 for CLK, adding one DIR pin.
   - Keeping five 8T245 as now is only safe on boards whose bus is all CMOS or pulled up hard. Not recommended.
2. **FPGA variant:** SA (with ADC, reports the target voltage as §5 asks) vs SC (cheaper, no ADC; the target
   voltage could only be a good/bad comparator input). This doc assumes SA.
3. **Power auto-select (§5):** this design always runs the pod from the cable and never from the target. That
   meets "must not back-power an unpowered target" simply, but the pod can't run with only target power. Is that
   acceptable for v1?
4. **CLK routing:** CLK is in U6 with the inputs at the other end of the board (pin 6 vs pins 16–26). A dedicated
   74LVC1T45 next to pin 6 (option B above) gives a short clean clock path and independent direction control.
5. **PCB technology:** the M153's 0.5 mm pitch needs about 3 mil traces to escape the second ring between
   outer-ring pads, and vias in the depopulated ball sites for the inner balls (`/IORQ`, `/RD`, translator
   controls, configuration pins). That probably means a 4-layer board at an HDI-capable fab (§9 item 14). Check
   with the fab before layout.
6. **Cable:** conductor type (twisted-pair ribbon vs round shielded), the handheld-end connector, and whether one
   +5 V pin carries the current (GH is rated 1 A per pin) are still open (§9 item 5).
7. **Power budget:** not estimated yet. Run the Quartus Power Analyzer on the full design (with T80) once the
   board top level exists. U7 drops 1.7 V; at 300 mA that is 0.5 W in a SOT-23-5, too hot. Below about 150 mA it
   is fine; otherwise use a small buck converter.
