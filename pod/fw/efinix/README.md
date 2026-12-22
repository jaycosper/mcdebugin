# Efinix Trion port: T20F169I4 (the pod FPGA)

The pod on an Efinix **Trion T20F169I4** (19,728 LEs, 169-ball FBGA 9 × 9 mm, −40 to 100 °C), the
pod board's FPGA since 2026-12-06 (`pod/docs/pod-hardware.md`, "T20F169 pod board"). It has a real pin
plan, PLL, LVDS and I/O registers, built with Efinity. It is not part of the CMake build. The
T13F169I4 (12,828 LEs) has the same package and die map and builds with
`run.sh --device T13F169 --name pod_t13`; it was the first Trion choice, but at 71 % with no room for
emulation mode and only 3 spare balls.

| File | What |
|------|------|
| `src/top_efx.sv` | Top level: `top_pod.sv` adapted to Trion (RUN mode's T80pa is in `pod_core`) |
| `files.f` | Source list (paths relative to `pod/fw/`) |
| `make_project.py` | Writes the Efinity project `pod_t20.xml` (git-ignored, absolute paths); default T20F169, grade I4; `--board t20dk` writes `pod_t20dk.xml` (T20F256, C4) |
| `make_peri.py` | Writes the Interface Designer file `pod_t20.peri.xml` (pins, PLL, LVDS, I/O registers) through Efinity's Python API, runs its design check, and generates `interface/pod_t20.pt.sdc` (git-ignored); `--board t20dk` does the same for the development kit |
| `pins_t20f169.csv` | Generated pod pin plan (signal, ball, type) |
| `pin_plan_t20f169.json` | Balls of the target signals, chosen for routing by `pod/hw/z80/tools/assign_pins.py`; read and checked by `make_peri.py` |
| `pins_t20f256_dk.csv` | Generated kit pin plan (signal, ball, type, kit connector: header pin, CON3/CON4 pin or LED); the wiring list for the bench prototype |
| `pod_trion.sdc` | T80 multicycle (5/4, as Quartus), false paths on the unregistered pins; clock and I/O-register timing come from `interface/<name>.pt.sdc` |
| `run.sh` | `scripts/fetch_t80.sh` (T80pa into `ext/T80`, shared with the CMake build), all of the above, then `efx_run pod_t20.xml --flow compile` (`run.sh --board t20dk`: the kit, `pod_t20dk.xml`; `--design golden`: the updater image below) |
| `src/top_golden.sv`, `files_golden.f`, `golden.sdc` | The golden (updater) image for the field update (`pod/docs/fw-update.md`): `run.sh --design golden` builds `pod_t20_golden` (`make_project.py` / `make_peri.py --design golden`) |
| `pins_t20f169_golden.csv`, `pins_t20f256_dk_golden.csv` | Generated pin lists of the updater image (link, flash, translator controls, LED) |
| `make_flash_image.py` | After both builds: merges them (Efinity's image merger, remote update) into the factory flash image `outflow/pod_t20_flash.hex` and cuts the field image `pod_t20_app.bin` + `pod_t20_app.json` (length, CRC, version) |

## Running it

1. Install Efinity (free; download from the Efinix Support Center, which needs a free account). Linux
   is supported. Used here: 2026.2.305 at
   `/mnt/shared-data/linux-programs/efinity-2026.2.305-linux-x64/efinity/2026.2`.
2. From `pod/fw/`: `EFINITY_HOME=<efinity>/2026.2 efinix/run.sh` (it sources Efinity's
   `setup.sh`; Efinity's tools need its own Python first on the PATH). About 4 minutes.
3. Results go to `efinix/outflow/`: resources (`*.res.csv`, `*.place.rpt`) and timing
   (`*.timing.rpt`). More paths: `efx_run pod_t20.xml --flow sta_tclsh -t <script>` with
   `report_timing -setup -npaths 300 -file <rpt>`.

`make_project.py`'s XML validates against Efinity 2026.2's `bin/enf_proj.xsd`. Efinity warns that
the system libstdc++ is newer than its bundled copy; the flow still passes.

Efinity's front end is stricter than Quartus: typedef input ports need `input var <type>` (shared
RTL changed accordingly), and `scripts/fetch_t80.sh` patches two non-standard VHDL constructs in
T80 (`u : work.X` instantiation, a 9-bit/4-bit `and`). Efinity reads the patched VHDL; Quartus and
Verilator use the GHDL netlist of the same sources (`pod/docs/emulation.md` section 13).

## What differs from `top_pod.sv`

- **No tri-states in the Trion core.** Every target pin is three core ports, `<pin>_in` / `_out` /
  `_oe`. The Interface Designer joins them into one bidirectional GPIO (Efinix's convention).
- **PLL:** in the Interface Designer: 50 MHz oscillator on `GPIOL_74_PLLIN0` (E3) → `PLL_TL0`
  (VCO 1000 MHz, post-divider ÷2, then ÷4) → `i_sys_clk` 125 MHz on a global clock, plus
  `i_pll_locked`; ÷8 → `i_rc_clk` 62.5 MHz, only for the internal reconfiguration block (AN 010
  Table 3: its clock ≤ 100 MHz; the tops re-register `reconfig_ctl`'s outputs on it).
- **LVDS link and probe:** true LVDS blocks in bank 4 without (de)serializer, so the core sees one
  bit each: link RX on RX12 (J13/K13), probe on RX10 (N11/N12), both with the on-chip 100 Ω
  termination (MAX 10 needs external resistors); link TX on TX09 (K6/L6), and the same data on
  TX08 (N6/M6, `o_link_tx2`) for the USB-C cable's second TX pair, so the handheld hears the pod
  with the plug either way round. TX08 blocks the TX06 balls (LVDS spacing rule), so `make_peri.py`
  keeps the earlier plan and moves only A10/A11, to side-bank balls J12/H13. Bank 4 is 3.3 V only and
  its LVDS runs from that 3.3 V, so no 2.5 V rail. The CLK0 pair can only be an LVDS PLL reference.
- **No on-chip ADC:** an I²C ADC (ADS1015) measures the target +5 V. `modules/pod_hk` reads it
  every 1 ms and `tgt_power` averages and thresholds it as with the MAX 10 ADC, so GET_STATUS
  reports real mV. The same I²C bus drives a TCA6408A I/O expander with the slow board signals (U6
  OE_n, CLK DIR, the `/RESET` driver: P2 = 0 pulls `/RESET` low), to save FPGA pins.
- **Translator groups:** data (DIR, OE_n), bus = A0–A15 + `/MREQ /IORQ /RD /WR` (OE_n), control =
  `/M1 /RFSH /HALT /BUSACK` (OE_n), one DIR shared by bus and control; U6 (CPU inputs) on the
  expander. Five FPGA pins instead of ten (`pod/docs/pod-hardware.md`).
- **I/O registers:** every target pin uses the I/O-cell input, output and OE registers (Quartus
  `FAST_*_REGISTER` in `top_pod`), so `top_efx` drives the pad values combinationally. The input
  register delays every target input alike, CLK included, so sampling is unchanged but CLK →
  output latency is one `sys_clk` (8 ns) longer than `top_pod`; removing one core input stage
  would recover it. Translator DIR/OE_n stay in fabric registers with unregistered pads: the
  I/O-cell registers power up at 0, which would enable the translators until `sys_clk` runs.
- **Pin plan** (`make_peri.py`, see `pins_t20f169.csv`): the Z80 bus on bank 4 as 3.3 V LVTTL,
  everything else on the side banks. Interface Designer limits that shaped it:
  - no LVTTL within 2 pair numbers of an LVDS pair in the same row (costs RX08/RX09 and TX08);
  - at most 16 LVTTL outputs/inouts per sub-bank (4A, the RX row; 4B, the TX row) for switching
    noise, so the spare 4A balls carry inputs only (target CLK, /NMI);
  - the SPI configuration pins (SS_N, CCK, CDI0), NSTATUS and TEST_N are not used. /BUSREQ,
    /WAIT, /INT and /RESET use the four configuration-strap balls (CBSEL1 D1, CBSEL0 D2, CBUS1
    G13, CBUS0 J11): they come through a translator that is off during configuration, so a board
    strap resistor sets the level. Check the strap values in the T20 datasheet before a layout.
  - CLK is on a side-bank ball (it could also drive the target CLK later).
  - 51 signals; 7 spare balls (6 side-bank, 1 strap).
  - **Board pin plan (2026-12-09):** the pools above are the rules; the balls of the 46 target,
    translator-control, LED and I2C signals now come from `pin_plan_t20f169.json`, chosen for
    routing by `pod/hw/z80/tools/assign_pins.py` (shortest total ball-to-translator-pin length).
    `make_peri.py` checks every entry against the same rules (eligible pool per signal kind, at
    most 16 outputs per bank-4 sub-bank, no ball twice) and Interface Designer checks the result.
    Without the file, the pools assign as before. `make_peri.py --dump-pools <json>` writes the
    pools for the board script. CDI1 (J2) now carries D3 and the strap balls are unused.
- **RUN mode** (`pod/docs/emulation.md`): on a bus grant the bus group turns to "read" before
  `/BUSACK` goes low; the control group stays driven. The `/RESET` pulse option drives expander P2.
- The `ramstyle`/`altera_attribute` hints in the shared RTL are Quartus-only and ignored here.
  Efinity infers the message and test-log RAMs as RAM blocks; check the resource report.

## Field update: golden image (2026-12-08, firmware 0.4.0)

Two images in the configuration flash (`pod/docs/fw-update.md`): the updater (`top_golden`, at 0,
loads at power-up) and the application (`top_efx`, at `0x100000`). Both enable the Interface
Designer's internal reconfiguration block (`RU`). Build all three outputs with:

```sh
EFINITY_HOME=<efinity>/2026.2 efinix/run.sh
EFINITY_HOME=<efinity>/2026.2 efinix/run.sh --design golden
(source <efinity>/2026.2/bin/setup.sh; efinix/make_flash_image.py)      # --board t20dk for the kit
```

| | Application `pod_t20` | Updater `pod_t20_golden` |
|---|---|---|
| Logic elements (XLR) | 10,478 of 19,728 (53 %) | 2,868 (15 %) |
| RAM blocks | 6 | 4 |
| Fmax `i_sys_clk` | **127.0 MHz**: setup +0.127 ns, hold +0.307 ns at 125 MHz | 132.8 MHz: +0.470 / +0.086 ns |
| Bitstream | 678,650 bytes | 678,650 bytes |

Kit (T20F256C4): application 134.2 MHz (+0.548 / +0.116 ns), updater 133.0 MHz (+0.479 / +0.119 ns),
same sizes.
With the board pin plan (2026-12-09). The updater's COMMIT CRC compare is registered (`S_CM_CHK`):
unregistered it missed 125 MHz by 0.66 ns once the new pins moved its placement. `pod_cmd`'s
RAM_TEST/ROM_CRC range count takes two stages (the MAX 10 dev kit build missed by 0.19 ns).

The merger places the updater at `0x000000` (CBSEL `2'b00`) and the application at `0x100000`
(`2'b01`), and patches 5 header bytes of each image; `pod_t20_app.bin` is the application as merged.

## Reference: the same design in Quartus

`top_efx.sv` with the real T80pa, compiled for the 10M16SAU169C8G with virtual pins, on 2026-12-05:

| | LEs | M9K | Timing at 125 MHz |
|---|---|---|---|
| Total | 8,206 / 15,840 (52 %) | 3 | setup +0.188 ns, hold +0.223 ns (Fmax 128 MHz) |
| `pod_core` | 5,537 | 3 | |
| `T80pa` | 2,507 | 0 | needs the multicycle constraint |

## Results: RUN mode (2026-12-07, firmware 0.4.0)

`pod_core` with the T80pa wired in (`cpu_z80`, `run_ctl`; `pod/docs/emulation.md` §13):

| | T20F169I4 (pod) | T20F256C4 (kit) |
|---|---|---|
| Logic elements (XLR) | 10,417 of 19,728 (53 %) | 10,417 (53 %) |
| Fmax `i_sys_clk` | **126.0 MHz**: setup +0.061 ns, hold +0.116 ns at 125 MHz | 130.1 MHz: +0.311 / +0.307 ns |
| RAM blocks | 6 | 6 |

The pod margin is thin; Fmax moves ±10 MHz with placement, so check it after every RTL change.
With the second link TX (`o_link_tx2`, A10/A11 on J12/H13), 2026-12-07: pod 10,564 LEs (54 %),
131.6 MHz (+0.399 / +0.184 ns); kit 126.8 MHz (+0.114 / +0.214 ns).
Efinity flattens the design and names T80's output registers after the nets they drive
(`u_pod_core/c_reg`, `u_cpu_z80/mcycle`, ...), so `pod_trion.sdc` lists those names in the T80
multicycle; with only `u_t80/*` the core's paths were timed at one clock (−8.6 ns).

Quartus at the same time: pod 10M16 9,855 LEs (62 %), setup +0.186 ns, hold +0.345 ns; dev kit
10M08 7,277 LEs (**90 %**), setup +0.023 ns. The dev kit keeps the T80 (its status feeds
`GET_RUN_STATUS`/`GET_CPU_REGS`) although it has no target: if the 10M08 runs out, leave the CPU out
of the dev-kit build.

## Results: T20F169I4, expander and ADC (2026-12-06)

| | T20F169I4 (pod) | T20F256C4 (kit) |
|---|---|---|
| Logic elements (XLR) | 9,278 of 19,728 (47 %) | 9,278 (47 %) |
| Fmax `i_sys_clk` | **134.9 MHz**: setup +0.586 ns, hold +0.116 ns at 125 MHz | 133.7 MHz: +0.520 / +0.307 ns |
| RAM blocks | 6 | 6 |
| `pod_hk` / `tgt_power` | 153 / 42 LUTs | |

Interface Designer's design check passes for both. The T20F169 has the T13's speed (same die family),
so the extra logic mostly buys placement room for emulation mode.

## Earlier results: T13F169I4 with pins, PLL, LVDS and I/O registers (2026-12-05)

After pipelining the shared RTL (below), **125 MHz is met**:

| | Count | Of the T13 |
|---|---|---|
| Logic elements (XLR) | 9,072 | 71 % |
| RAM blocks | 6 | 4 % |
| I/O | 43 inputs, 148 outputs (core side) | |
| Fmax `i_sys_clk` | **140.2 MHz** | slack at 125 MHz: setup +0.866 ns, hold +0.214 ns |
| I/O-register paths at 125 MHz | setup ≥ +1.47 ns, hold ≥ +0.73 ns | met |

With firmware 0.3.0 (GET_PINS activity). Right after the pipelining it was 136.0 MHz at 8,579
XLR; the activity logic shifted placement (down to 120 MHz), and more `pod_cmd`/`pod_test`/
`pod_sig` paths were registered. Fmax moves by ±10 MHz with placement alone, so treat about
130 MHz as the expected figure. Before pipelining: Fmax 106.2 MHz (−1.413 ns at 125 MHz, 188 failing endpoints). Real pins, PLL
and I/O registers changed almost nothing compared with the pinless trial (107.4 MHz).

### Pipelining for Trion

Efinity maps wide compares to LUT chains (a 24-bit `<` took 11 levels), and Trion routing costs
about 0.5–1 ns per net, so anything past about 7 levels misses 8 ns. The fixes use the fact that the
slow logic only acts every few clocks (target clock edges are at least 5 clocks apart, commands
much further):

- `tgt_clock`: the monitor runs as a 3-stage pipeline after each period (min/max compares per
  byte); the loss time-out compare and the NCO step clamp are split into two registered halves
  (loss is declared 2 clocks later, against a 10 µs default).
- `z80_bus`: the wait-limit compare (`n_waits >= i_max_waits`) is registered, in two stages.
- `pin_test`: `i_ready` (combinational through `tgt_xlat` and the top level) is registered, with
  a stale sample ignored after a direction change.
- `pod_cmd`: S_EXEC's dispatch decode, `wr_n`, the RAM test range (`end - start + 1`) and
  `end < base` are computed ahead; a registered "more to issue" flag replaces `issued != n_bytes`.
- `pod_cmd`: the command decode table and response layout are registered while the payload is
  fetched.
- `pod_test`: passes are counted down instead of comparing `iss_pass + 1 == passes`; the sweep end
  is a down-counter; read compares are made when the result is captured.
- `pod_sig`: the start/stop address matches are computed when the cycle is captured, the sample
  strobe `take` is a register, and window results are recorded one clock after the close. The
  32-bit sample count is two 16-bit halves with a registered carry (low half all ones).

All module testbenches pass. The MAX 10 builds gain margin too: pod (10M16) setup slack +0.189 →
+0.479 ns, dev kit +0.169 → +0.381 ns. The Interface Designer design check passes with no
warnings.

## Earlier trial: Trion T13F169, C4, no pin plan, Efinity 2026.2 (2026-12-05)

| | Count | Of the T13 |
|---|---|---|
| Logic elements (XLR) | 8,487 | 66 % (LUTs/adders 7,111 = 55 %, registers 3,480 = 27 %) |
| `pod_core` LUTs | 3,951 | |
| `T80pa` LUTs | 2,184 | |
| RAM blocks (5 kbit) | 6 | 4 % (the three 64 x 32 RAMs, two blocks each) |
| Fmax `sys_clk` | **107.4 MHz** | 125 MHz target missed: slack −1.314 ns |

- **It fits**, at about the MAX 10 count (8,206 LEs in Quartus). The T13F169 and T20F169 use the same
  die in Efinity's device map, so a T20 gives more room but the same speed.
- **Speed grades** (same netlist, placed and routed per grade): C4 107.4 MHz, I4 107.4 MHz (−40 to
  100 °C, same speed), C3 83.3 MHz. C3 (the cheapest T13/T20 part) misses even 100 MHz; plan on C4/I4.
- **125 MHz misses by up to 1.3 ns** (C4 timing model). At least 300 endpoints fail (the report was
  capped at 300), spread over roughly a dozen places in `pod_core`. The T80, under its multicycle constraint, is not
  among them. Worst first:
  - `max_waits` → `z80_bus` read-data capture enable (13 LUT levels);
  - `pt_drive` → `pin_test` state;
  - `tgt_clock` period min/max and NCO step math;
  - `pod_sig` window compare, `pod_test` internals, `msg_decoder` → `pod_core`, `pod_cmd`.
- Closed since by pipelining those paths (results above). The speed-grade numbers here are for
  the earlier RTL; C3 has not been rerun.

## Development kit

Efinix's **Trion T20 BGA256 Development Kit** (T20F256C-DK, DigiKey/Future Electronics, about
$150–190; Efinix lists it for T20 and T13 development) is the closest board. It carries a T20F256
(same logic family, bigger package), so it runs this RTL with its own pin plan, but not the
F169 pinout or the bank-4 rules above.

`run.sh --board t20dk` builds it (`pod_t20dk.xml`, T20F256C4). The pins (`pins_t20f256_dk.csv`)
follow `pod/docs/bench-bom.md` and the kit user guide (T20F256-DK-UG v1.9, tables 2–7 and 10–11):

- 50 MHz oscillator (J3 at its default, pins 1–2) on `GPIOR_157_PLLIN` → `PLL_BR0` → 125 MHz.
- Link RX on CON3 pins 9/7 (RX12 P/N), probe on CON3 19/17 (RX10), link TX on CON4 23/21 (TX09) and
  29/27 (TX08, second TX);
  100 Ω terminations on chip.
- H4: A0–A15 (pins 3–18), D0–D7 (19–26), /M1 /MREQ /IORQ /RD /WR /RFSH /HALT (27–33).
- H2: /BUSACK (4), CLK (5), /WAIT /INT (7, 8: the CBSEL straps, translator inputs only), /NMI
  /BUSREQ /RESET (9–11). CLK goes through its own 74LVC1T45, DIR from the expander. H2.3
  (`GPIOL_74`, PLL input) and H2.6 (NSTATUS) are left free; H2.25–34 spare.
- I²C to the expander and ADC on H2.12 (SCL) and H2.13 (SDA); translator controls on H2.14–19 (data
  DIR, data OE_n, shared DIR, bus OE_n, control OE_n); H2.20–24 free.
- LEDs: D3 = link active (`o_led_n`).
- **`--link uart`** (`run.sh --board t20dk --link uart`, both designs): the link as a plain 3.3 V
  UART for the Nucleo's USART6 wired directly, as with the MAX 10 kit: RX on H3.11 (`GPIOR_110`,
  weak pull-up), TX on H3.12 (`GPIOR_111`); probe and TX2 stay LVDS. Pins in
  `pins_t20f256_dk_uart.csv` (`_golden` for the updater); wiring in `pod/docs/bench-bom.md`
  step 1. The outputs keep the `pod_t20dk` names, so build either link, not both.
- Kit builds put weak pull-ups on every target pin: on the bare kit the floating inputs read low,
  so `/WAIT` looked active and every bus cycle ran to the wait limit (READ timed out). Pulled up,
  the kit answers like the MAX 10 kit (no clock, data FF). First run on the kit (2026-12-11,
  `--link uart`, Nucleo console bring-up): all bring-up tests pass, 8-byte ECHO round trip
  22.95 µs, 6,400 soak ECHOs without an error.
- **Loading the kit** (on-board FT2232H; `ftdi_pgm.sh` in `<efinity>/pgm/bin`, after sourcing
  `setup.sh`; `-l` lists the URL, e.g. `ftdi://0x0403:0x6010:8:2c/1`):
  - JTAG, volatile: `ftdi_pgm.sh -m jtag -u <url> outflow/pod_t20dk.bit`. Works.
  - SPI passive, volatile: `-m passive` with the `.bit` copied to a `.hex` name (its header says
    passive; the tool insists on `.hex`). Works.
  - Flash: `-m active -u <url> outflow/pod_t20dk_flash.hex` (updater + application + commit
    record). The programmer releases CRESET afterwards and the kit boots from flash.
  - **Flash boot fix (2026-12-21, measured with a logic analyser on H1):** two bitstream options
    in `make_project.py`, both needed on the pod board too:
    1. `oscillator_clock_divider` was not set. Efinity then ran the configuration clock at
       ~83 MHz after the header, not the documented default DIV8. The flash data came back
       corrupt, NSTATUS fell after ~63 ms and CDONE stayed low. With DIV8 set explicitly, CCK
       runs at ~10.9 MHz and a T20 image loads in 0.505 s.
    2. `spi_low_power_mode` (tool default: on) puts the flash into deep power-down (`0xB9`) right
       after loading. The updater then read all `0xFF` (JEDEC ID, commit record) and never booted
       the application. It is now off.
  - Boot sequence on the kit, from CRESET (decoded from the capture):
    - `0xAB` wake-up, then `0x0B` reading the updater at 0 (0.505 s); CDONE high.
    - The updater reads the JEDEC ID and the commit record at `0x1FF000`, then CRCs the
      application at `0x100000` with `0x03` (174 ms, ~31 MHz).
    - The 100 ms boot window, then reconfiguration (CDONE low): `0xAB`, `0x0B` at `0x100000`.
    - CDONE high again 1.284 s after CRESET. The application runs ~1.3 s after reset.
  - The kit holds the FPGA in reset after power-up until CRESET toggles (kit guide v1.9, "Reset"):
    press SW1 after power-on to load from flash.
- H2 and H4 need VCCIO 3.3 V (H7/H8 shunts on pins 5–6, the default).

| T20F256C4 kit (2026-12-05) | |
|---|---|
| Logic elements (XLR) | 9,072 of 19,728 (46 %) |
| Fmax `i_sys_clk` | **133.0 MHz**: setup +0.481 ns, hold +0.307 ns at 125 MHz |
| I/O-register paths at 125 MHz | setup ≥ +1.08 ns, hold ≥ +0.56 ns |

Interface Designer's design check passes.

## F169 package and I/O, T13 and T20 (from Efinity's package/die files and the Trion packaging guide)

- **Package:** 169-ball FBGA, 9 × 9 mm, **0.65 mm pitch** (MAX 10 U169: 11 × 11 mm, 0.8 mm).
- **73 user I/O:** 31 GPIO (banks 1/3, 1.8/2.5/3.3 V) and 42 balls in bank 4 (4A/4B), which is
  **3.3 V only**. Bank 4 holds the LVDS blocks: 8 TX pairs, 11 RX pairs, plus the CLK0 and RX12 pairs.
  No extra 2.5 V rail is needed for LVDS (unlike MAX 10 bank 3).
- **LVDS balls as GPIO:** every P/N ball can be its own 3.3 V LVTTL pin with output, OE, input
  and I/O registers (`lvttl1`/`lvttl2` modes), so they can carry the Z80 bus. No pull-down; slew
  and drive options depend on the block.
- **Rings:** user I/O per ball ring from the edge: 28 / 19 / 19 / 7. The pod uses 53 balls
  (50 signals, three of them LVDS pairs); with the 47 in the outer two rings, some come from
  ring 3.
- **Configuration:** external SPI flash on `SS_N`, `CCK`, `CDI0` (GPIOL), so a few GPIOL pins
  are tied up.
