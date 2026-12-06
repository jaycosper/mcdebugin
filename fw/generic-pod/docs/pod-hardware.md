# Pod board hardware

Board-level decisions and parts for the Z80 pod: an FPGA between the rows of a 40-pin DIP plug, level
translators to the target, and a cable to the handheld. FPGA ball assignment: `pod-pinout.md`. Requirements:
`requirements.md` §5 (pod), §6 (link), §9 (open items). This is a first pass; open issues are at the end.

## Block diagram

```
 cable (10 conductors, from the handheld)
 +5V, GND --> U8 LDO 3.3 V --+--> FPGA VCC_ONE, VCCA, VCCIO 1A/1B/2/5/6/8; U7 VCCA
                             +--> U9 LDO 2.5 V --> FPGA VCCIO 3 (LVDS)
 link RX pair  --100R--> FPGA bank 3 (LVDS in)
 link TX pair  <-------- FPGA bank 3 (true LVDS out)
 probe pair    --100R--> FPGA bank 3 (LVDS in)
 Y1 50 MHz --> FPGA CLK1p --> PLL (125 MHz sys_clk)

 target CPU socket (DIP-40)
 +5 V (pin 11) --+--> U10 LDO 3.3 V ("VXL") --> U2..U6 VCC
                 +--> U7 VCCB
                 +--> divider --> FPGA ANAIN1
 GND (pin 29) ---- pod GND

 FPGA (3.3 V) <==> U2..U6 SN74LVC245A (VXL)  <==> 33R <==> DIP: D, A, control
 FPGA (3.3 V) <==> U7 74LVC1T45 (3.3 V / 5 V) <==> 33R <==> DIP pin 6 (CLK)
```

## Decisions

1. **FPGA: 10M16SAU169C8G.** 11 x 11 mm UBGA, 0.8 mm pitch, single 3.3 V supply, configuration from internal
   flash (no configuration device). The SA variant's ADC measures the target voltage (§5). Changed from the
   10M08SAM153 (8 x 8 mm, 0.5 mm) on 2026-12-05: test mode plus the T80 core for emulation mode is about 8,200
   LEs, more than the 10M08's 8,064; the 10M16 has 15,840. The 10M08 M153 was also on a 52-week lead time, and the
   0.8 mm pitch avoids HDI escape routing. The pod logic alone is 5,933 LEs (37 %) on the 10M16. 11 mm still fits
   between the DIP rows (15.24 mm).
2. **Bus translation: five SN74LVC245A** (U2–U6), 3.3 V supply, one DIR and one OE_n each from the FPGA:

   | Ref | Signals | DIP pins | Normal direction |
   |-----|---------|----------|------------------|
   | U2 | D0–D7 | 7–10, 12–15 | Both, switched every cycle |
   | U3 | A0–A7 | 30–37 | Pod → target |
   | U4 | A8–A15 | 38–40, 1–5 | Pod → target |
   | U5 | `/M1` `/MREQ` `/IORQ` `/RD` `/WR` `/RFSH` `/HALT` `/BUSACK` | 18–23, 27, 28 | Pod → target |
   | U6 | `/WAIT` `/INT` `/NMI` `/BUSREQ` `/RESET` | 16, 17, 24–26 | Target → pod |

   - **Why not the 74LVC8T245:** with its target side at 5 V, its inputs need VIH ≥ 3.5 V. A 1980s Z80 board
     drives the bus from LS-TTL, ROMs and RAMs, which only guarantee VOH 2.4–2.7 V, so reads would be marginal.
     The LVC245A's inputs are 5 V tolerant with TTL thresholds (VIH 2.0 V, the same as a real Z80). Its 3.3 V
     outputs are valid TTL highs, and that is all a board built for an NMOS Z80 (VOH ≥ 2.4 V) can rely on.
   - Every group can be turned around, so the pod can read or drive any pin (pin-state capture, pin short test).
   - Group OE_n gives Hi-Z per group: data bus between cycles (§5), and address/control on `/BUSACK`.
   - Direction changes are break-before-make (`modules/tgt_xlat`): OE_n high, then DIR (and the FPGA's own
     output enable), then OE_n low, one `sys_clk` apart, so no translator side is ever driven from both ends.
     The data group (U2) idles in the read direction (target side Hi-Z) and turns around for each write.
   - U6's three spare channels have both A and B pins tied to GND. That is safe in either direction: an output
     driving low into GND is no conflict.
3. **CLK: its own 74LVC1T45** (U7), A side 3.3 V from the pod, B side from the target's +5 V, DIR from the FPGA
   (`o_clk_dir`, 10 kΩ pull-down, so it reads by default).
   - The Z80's CLK input needs VIH ≥ VCC − 0.6 V, so a target's clock swings to nearly 5 V and reads cleanly
     through a 5 V CMOS input.
   - Driving the target clock (§9 item 12) needs that full swing for the Z80 peripherals on CLK (CTC, PIO, SIO);
     a 3.3 V part couldn't give it.
   - It sits next to DIP pin 6, so the clock path is short and away from the other groups.
   - With the target unpowered (VCCB = 0) its B side is Hi-Z.
4. **Translator supply from the target: "VXL", 3.3 V regulated from DIP pin 11** by U10. This keeps the property
   that made the 8T245 attractive: **with the target unpowered, every translator is unpowered and Hi-Z** (all six
   parts have Ioff, partial power-down protection). So the pod cannot back-power the target (§5), whatever the
   FPGA does. With the target powered and the pod unpowered, the OE_n pull-ups (10 kΩ to VXL) hold U2–U6 off.
   - The FPGA measures the target voltage (ADC, decision 7) to report it in GET_STATUS, and keeps the
     translators disabled (`tgt_xlat`) until it has been ≥ 4.5 V for 10 ms; they turn off again below 4.25 V
     (`modules/tgt_power`).
   - **Bleeder: 1 kΩ on VXL.** Target-side pull-ups (below) to 5 V push about 0.2 mA per line back into VXL
     through any LVC245A output driving high, up to about 1.5 mA in total. An LDO can't sink current, so the
     bleeder (3.3 mA) keeps VXL from rising.
5. **Series resistors, 33 Ω, on every target-side line** (4-element arrays). LVC edges are around 1–2 ns into
   unterminated 1980s traces; the resistors damp ringing (a ringing CLK or `/WR` is a false edge) and limit
   current if the pod and a target driver fight. Fitted by default; can be replaced by 0 Ω.
6. **Pull-ups to target +5 V:** 10 kΩ on D0–D7 (a read from empty space returns 0xFF instead of a floating
   input), 47 kΩ on `/WAIT` `/INT` `/NMI` `/BUSREQ` `/RESET`. Most boards already have pull-ups on those inputs;
   47 kΩ in parallel is harmless. They are powered by the target, so they can't back-power it.
7. **Pod power: from the cable.** The handheld supplies +5 V; U8 (3.3 V, 1 A) feeds the FPGA and U7's A side,
   and U9 (2.5 V) feeds bank 3. The pod's supply never connects to DIP pin 11. The target's +5 V only powers the
   translators (decisions 3 and 4) and is measured through a divider (20 kΩ / 10 kΩ: 5.5 V → 1.83 V) into ANAIN1.
   See open issue 1 for the "either source" part of §5.
   - ADC: internal 3.3 V reference, 12 bits (2.4 mV per LSB at the target, full scale 9.9 V), 1 MS/s, averaged
     over 16 samples. The divider's source impedance (6.7 kΩ) is high for a sampling ADC; put a capacitor
     (around 10 nF) from ANAIN1 to REFGND so each sample charges from it. The supply is DC, so the slow RC
     costs nothing. Connect ADC_VREF (D3) and REFGND (E2) per the MAX 10 pin connection guidelines for the
     internal reference.
   - **Using the ADC makes bank 1A analog-only:** Quartus reserves all eight `ADC1IN` balls there, so no target
     signal may use bank 1A (`pod-pinout.md`).
8. **Clock: 50 MHz 3.3 V CMOS oscillator** into CLK1p (ball H4), the same input frequency as the dev kit, so
   `main_pll` (×5/2 → 125 MHz `sys_clk` on C1; C0 = 10 MHz for the ADC, which can only be clocked from C0) is
   shared.
9. **Link and probe: FPGA LVDS, no transceivers** (§6). Bank 3 has the only true LVDS transmitters and needs
   VCCIO 2.5 V. MAX 10 has no on-chip LVDS termination: 100 Ω across each receive pair at the FPGA. **No
   fail-safe bias:** the pod is powered by the same cable, so its receivers are never live with the cable
   unplugged. The handheld must keep its LVDS drivers enabled whenever it powers the pod.
10. **Cable connector (proposed): 10-pin JST GH (1.25 mm, latching),** 1 m cable. Pairs adjacent, separated by
    grounds:

    | Pin | Signal | Pin | Signal |
    |-----|--------|-----|--------|
    | 1 | +5 V | 6 | Link TX+ (pod → handheld) |
    | 2 | GND | 7 | Link TX− |
    | 3 | Link RX+ (handheld → pod) | 8 | GND |
    | 4 | Link RX− | 9 | Probe+ |
    | 5 | GND | 10 | Probe− |

    **Option under evaluation: USB-C** (24-pin receptacle, full-featured passive cable; bench parts and
    wiring in `bench-bom.md` section B2). Smaller than any RJ45, shielded, and an off-the-shelf cable.
    The cable has 5 pairs: D+/D− and four SuperSpeed pairs. A flipped plug swaps the SuperSpeed
    pairs, though a TX pair always meets an RX pair, while D+/D− doesn't move (each board ties both
    receptacle rows). So with no orientation logic:
    - link handheld → pod on D+/D−;
    - link pod → handheld: the pod drives the same data on TX1 and TX2 (a second FPGA LVDS TX), the
      handheld listens on RX1;
    - probe: the handheld drives TX1 and TX2 (two drivers), the pod listens on RX1;
    - 100 Ω across each unused RX pair; VBUS = cable +5 V; GND.
    - CC: Rd 5.1 kΩ on the pod's CC1 and CC2, Rp on the handheld; the handheld turns its +5 V load
      switch on only when it sees Rd (pod detect; no +5 V into a laptop or charger). It must tell Rd
      from Ra, the ~1 kΩ an unpowered cable e-marker puts on the other CC line. No VCONN; SBU unused.
    - Costs: the 24-pin receptacle (0.5 mm pitch, SMT; USB 2.0-only 16-pin receptacles lack the
      SuperSpeed pairs), so 4 layers; low-capacitance ESD arrays. Pairs are 85–90 Ω against 100 Ω
      termination, harmless at 10 Mbit/s over ≤ 2 m. Passive cables only.
    - Main risk: users grab a USB 2.0-only (charging) cable. The handheld can see the pod (CC) but get
      no reply, and should say "use a full-featured USB-C cable"; a captive or labelled cable avoids it.

11. **JTAG: Tag-Connect TC2050 footprint** (no part on the board). JTAG pins stay dedicated (JTAG pin sharing
    off). Pull-ups per the MAX 10 pin connection guidelines: TMS and TDI 10 kΩ up, TCK 1 kΩ down; nCONFIG,
    nSTATUS and CONF_DONE 10 kΩ up; CONFIG_SEL 10 kΩ down.
12. **One status LED** (ball F8, active low).

## BOM

| Ref | Qty | Part | Package | Notes |
|-----|-----|------|---------|-------|
| U1 | 1 | Intel MAX 10 10M16SAU169C8G | UBGA-169, 11 x 11 mm, 0.8 mm | FPGA |
| U2–U6 | 5 | TI SN74LVC245ARGYR | VQFN-20, 4.5 x 3.5 mm | Bus translators (VXL); PW (TSSOP-20) if space allows |
| U7 | 1 | TI SN74LVC1T45DCKR | SC-70-6 | CLK translator (3.3 V / target 5 V) |
| U8 | 1 | TI TLV75733PDBVR | SOT-23-5 | Pod 3.3 V, 1 A, from the cable |
| U9 | 1 | TI TLV70025DDCR | SOT-23-5 | 2.5 V, bank 3 only |
| U10 | 1 | TI TLV70033DDCR | SOT-23-5 | VXL 3.3 V from target +5 V, 200 mA |
| Y1 | 1 | 50 MHz 3.3 V CMOS oscillator (e.g. SiTime SiT8008) | 2.0 x 1.6 mm | |
| J1 | 1 | JST SM10B-GHS-TB | GH 10-pin, right angle | Cable; see open issue 4 |
| J2 | – | Tag-Connect TC2050-IDC-NL footprint | – | JTAG, no part |
| P1 | 2 | 1 x 20 machined-pin male strip, 2.54 mm | through hole | DIP-40 plug, rows 15.24 mm apart |
| RN1–RN10 | 10 | 33 Ω x 4 array | 0402 x 4 | Series, target side (38 of 40 used) |
| RN11–RN12 | 2 | 10 kΩ x 4 array | 0402 x 4 | D0–D7 pull-ups to target +5 V |
| RN13–RN14 | 2 | 47 kΩ x 4 array | 0402 x 4 | CPU-input pull-ups (5 used) |
| R | 2 | 100 Ω 1 % | 0402 | LVDS receive termination |
| R | 10 | 10 kΩ | 0402 | OE_n x 5 (to VXL), CLK DIR pull-down, nCONFIG, nSTATUS, CONF_DONE, CONFIG_SEL |
| R | 2 | 10 kΩ | 0402 | TMS, TDI |
| R | 2 | 1 kΩ | 0402 | TCK pull-down, LED |
| R | 1 | 1 kΩ | 0402 | VXL bleeder |
| R | 2 | 20 kΩ, 10 kΩ 1 % | 0402 | Target +5 V divider |
| D1 | 1 | LED | 0603 | Status |
| FB1 | 1 | Ferrite bead, 600 Ω @ 100 MHz | 0402 | VCCA (PLL/ADC supply) filter |
| C | ~31 | 100 nF X7R | 0201/0402 | 20 at the FPGA (one per supply ball), 1 per 245A, 2 for U7, oscillator, divider, VXL |
| C | 6 | 1 µF X7R | 0402 | LDO inputs and outputs |
| C | 4 | 10 µF X5R | 0603 | Cable +5 V, 3.3 V, 2.5 V, target +5 V |

About 90 parts, 10 ICs.

## Placement notes

- The FPGA sits centred between the DIP rows, unrotated (`pod-pinout.md`). Between the rows there are about
  13.5 mm of usable width and about 18 mm above and below the FPGA.
- Translators go next to their DIP pins: U4 (A8–A15) at the pin 1/40 end; U3 (A0–A7) beside it toward pins
  30–37; U2 (D0–D7) toward pins 7–15; U7 at pin 6; U5 and U6 at the pin 20/21 end, with the cable connector,
  LDOs and LVDS resistors. U10 (VXL) belongs near pin 11.

## Open issues

1. **Power "auto-select" (§5).** When the requirements were written, the choice was "Either / auto-select:
   cable power with target +5 V sensing; pod reports target voltage". This design does the cable power and the
   sensing, but the pod never runs from the target's +5 V, so it is dead without the handheld's cable power. A
   real either-source design adds an ideal-diode OR (or power mux) between the cable +5 V and pin 11. It must
   block reverse current both ways, or the cable would power the target through it. Proposal: cable only for v1.
2. **PCB technology:** with the U169's 0.8 mm pitch, all target signals and translator controls are on the outer
   two ball rings and escape on the top layer (one trace between balls, about 4–5 mil). Inner balls (LED,
   configuration, power) take ordinary through vias between balls. A standard 4-layer board should do; check the
   fab's BGA rules before layout.
3. **Power budget:** not estimated yet. Run the Quartus Power Analyzer on the full design (with T80) once the
   board top level exists. U8 drops 1.7 V; at 300 mA that is 0.5 W in a SOT-23-5, too hot. Below about 150 mA it
   is fine; otherwise use a small buck converter. U10 carries only the translators' switching current, tens of
   mA.
4. **Cable:** conductor type (twisted-pair ribbon vs round shielded), the handheld-end connector, and whether one
   +5 V pin carries the current (GH is rated 1 A per pin) are still open (§9 item 5). USB-C (decision 10 option)
   would settle all three with an off-the-shelf shielded cable (VBUS rated 3 A); being evaluated on the bench.
5. **3.3 V drive into CMOS-threshold target inputs.** A target that feeds Z80 outputs into 74HC (not HCT) or other
   CMOS-threshold inputs needs ≥ 3.5 V and would not see the pod's 3.3 V high. Such a board is already out of spec
   for an NMOS Z80 (VOH 2.4 V), so this should be rare; CMOS-Z80 (Z84C00) designs are the likely exception.
