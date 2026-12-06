# Efinix Trion port: T13F169I4

A port of the pod to an Efinix **Trion T13F169I4** (12,828 LEs, 169-ball FBGA, −40 to 100 °C), the
cheaper candidate for the MAX 10 10M16. It has a real pin plan, PLL, LVDS and I/O registers, built
with Efinity. It is not part of the CMake build.

| File | What |
|------|------|
| `src/top_efx.sv` | Trial top level: `top_pod.sv` adapted to Trion, plus a T80pa core |
| `files.f` | Source list (paths relative to `fw/generic-pod/`) |
| `fetch_t80.sh` | Downloads T80pa (MiSTer, VHDL) at a pinned commit into `_ext/T80` (git-ignored) |
| `make_project.py` | Writes the Efinity project `pod_t13.xml` (git-ignored, absolute paths); default grade I4 |
| `make_peri.py` | Writes the Interface Designer file `pod_t13.peri.xml` (pins, PLL, LVDS, I/O registers) through Efinity's Python API, runs its design check, and generates `interface/pod_t13.pt.sdc` (git-ignored) |
| `pins_t13f169.csv` | Generated pin plan (signal, ball, type) |
| `pod_t13.sdc` | T80 multicycle, false paths on the unregistered pins; clock and I/O-register timing come from `interface/pod_t13.pt.sdc` |
| `run.sh` | All of the above, then `efx_run pod_t13.xml --flow compile` |
| `lint/T80pa_stub.sv` | T80pa port stub, only for Verilator lint of `top_efx.sv` |

## Running it

1. Install Efinity (free; download from the Efinix Support Center, which needs a free account). Linux
   is supported. Used here: 2026.2.305 at
   `/mnt/shared-data/linux-programs/efinity-2026.2.305-linux-x64/efinity/2026.2`.
2. From `fw/generic-pod/`: `EFINITY_HOME=<efinity>/2026.2 efinix/run.sh` (it sources Efinity's
   `setup.sh`; Efinity's tools need its own Python first on the PATH). About 4 minutes.
3. Results go to `efinix/outflow/`: resources (`*.res.csv`, `*.place.rpt`) and timing
   (`*.timing.rpt`). More paths: `efx_run pod_t13.xml --flow sta_tclsh -t <script>` with
   `report_timing -setup -npaths 300 -file <rpt>`.

`make_project.py`'s XML validates against Efinity 2026.2's `bin/enf_proj.xsd`. Efinity warns that
the system libstdc++ is newer than its bundled copy; the flow still passes.

Efinity's front end is stricter than Quartus: typedef input ports need `input var <type>` (shared
RTL changed accordingly), and `fetch_t80.sh` patches two non-standard VHDL constructs in T80
(`u : work.X` instantiation, a 9-bit/4-bit `and`).

## What differs from `top_pod.sv`

- **No tri-states in the Trion core.** Every target pin is three core ports, `<pin>_in` / `_out` /
  `_oe`. The Interface Designer joins them into one bidirectional GPIO (Efinix's convention).
- **PLL:** in the Interface Designer: 50 MHz oscillator on `GPIOL_74_PLLIN0` (E3) → `PLL_TL0`
  (VCO 1000 MHz, ÷8) → `i_sys_clk` 125 MHz on a global clock, plus `i_pll_locked`.
- **LVDS link and probe:** true LVDS blocks in bank 4 without (de)serializer, so the core sees one
  bit each: link RX on RX12 (J13/K13), probe on RX10 (N11/N12), both with the on-chip 100 Ω
  termination (MAX 10 needs external resistors); link TX on TX09 (K6/L6). Bank 4 is 3.3 V only and
  its LVDS runs from that 3.3 V, so no 2.5 V rail. The CLK0 pair can only be an LVDS PLL reference.
- **No ADC:** `i_tgt_pwr_comp` comes from an external comparator on the target +5 V. Power good needs
  it high for 10 ms, as `tgt_power` does. GET_STATUS reports 0 mV. A real board would add a small
  SPI/I²C ADC for the mV reading.
- **I/O registers:** every target pin uses the I/O-cell input, output and OE registers (Quartus
  `FAST_*_REGISTER` in `top_pod`), so `top_efx` drives the pad values combinationally. The input
  register delays every target input alike, CLK included, so sampling is unchanged but CLK →
  output latency is one `sys_clk` (8 ns) longer than `top_pod`; removing one core input stage
  would recover it. Translator DIR/OE_n stay in fabric registers with unregistered pads: the
  I/O-cell registers power up at 0, which would enable the translators until `sys_clk` runs.
- **Pin plan** (`make_peri.py`, see `pins_t13f169.csv`): the Z80 bus on bank 4 as 3.3 V LVTTL,
  everything else on the side banks. Interface Designer limits that shaped it:
  - no LVTTL within 2 pair numbers of an LVDS pair in the same row (costs RX08/RX09 and TX08);
  - at most 16 LVTTL outputs/inouts per sub-bank (4A, the RX row; 4B, the TX row) for switching
    noise, so the spare 4A balls carry inputs only (target CLK, /NMI);
  - the SPI configuration pins (SS_N, CCK, CDI0), NSTATUS and TEST_N are not used. /BUSREQ,
    /WAIT, /INT and /RESET use the four configuration-strap balls (CBSEL1 D1, CBSEL0 D2, CBUS1
    G13, CBUS0 J11): they come through a translator that is off during configuration, so a board
    strap resistor sets the level. Check the strap values in the T13 datasheet before a layout.
  - 56 signals; spare: H11, H13, J12.
- **T80pa** runs from `sys_clk` with its own enables (8 clocks apart), and its outputs are XOR-folded
  into `o_t80_obs`. That is only so synthesis keeps the core; emulation mode is not designed yet.
- The `ramstyle`/`altera_attribute` hints in the shared RTL are Quartus-only and ignored here.
  Efinity infers the message and test-log RAMs as RAM blocks; check the resource report.

## Reference: the same design in Quartus

`top_efx.sv` with the real T80pa, compiled for the 10M16SAU169C8G with virtual pins, on 2026-12-05:

| | LEs | M9K | Timing at 125 MHz |
|---|---|---|---|
| Total | 8,206 / 15,840 (52 %) | 3 | setup +0.188 ns, hold +0.223 ns (Fmax 128 MHz) |
| `pod_core` | 5,537 | 3 | |
| `T80pa` | 2,507 | 0 | needs the multicycle constraint |

## Results: T13F169I4 with pins, PLL, LVDS and I/O registers (2026-12-05)

After pipelining the shared RTL (below), **125 MHz is met**:

| | Count | Of the T13 |
|---|---|---|
| Logic elements (XLR) | 9,030 | 70 % |
| RAM blocks | 6 | 4 % |
| I/O | 43 inputs, 148 outputs (core side) | |
| Fmax `i_sys_clk` | **129.9 MHz** | slack at 125 MHz: setup +0.303 ns, hold +0.306 ns |
| I/O-register paths at 125 MHz | setup ≥ +2.06 ns, hold ≥ +0.75 ns | met |

With firmware 0.3.0 (GET_PINS activity). Right after the pipelining it was 136.0 MHz at 8,579
XLR; the activity logic shifted placement, and two more `pod_cmd`/`pod_test` paths were
registered to stay above 125 MHz. Before pipelining: Fmax 106.2 MHz (−1.413 ns at 125 MHz, 188 failing endpoints). Real pins, PLL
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
  strobe `take` is a register, and window results are recorded one clock after the close.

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

## T13F169 package and I/O (from Efinity's package/die files and the Trion packaging guide)

- **Package:** 169-ball FBGA, 9 × 9 mm, **0.65 mm pitch** (MAX 10 U169: 11 × 11 mm, 0.8 mm).
- **73 user I/O:** 31 GPIO (banks 1/3, 1.8/2.5/3.3 V) and 42 balls in bank 4 (4A/4B), which is
  **3.3 V only**. Bank 4 holds the LVDS blocks: 8 TX pairs, 11 RX pairs, plus the CLK0 and RX12 pairs.
  No extra 2.5 V rail is needed for LVDS (unlike MAX 10 bank 3).
- **LVDS balls as GPIO:** every P/N ball can be its own 3.3 V LVTTL pin with output, OE, input
  and I/O registers (`lvttl1`/`lvttl2` modes), so they can carry the Z80 bus. No pull-down; slew
  and drive options depend on the block.
- **Rings:** user I/O per ball ring from the edge: 28 / 19 / 19 / 7. The pod needs about 55
  (49 target/translator + link and probe pairs + oscillator, comparator, LED, ADC); with the 47 in
  the outer two rings, some must come from ring 3.
- **Configuration:** external SPI flash on `SS_N`, `CCK`, `CDI0` (GPIOL), so a few GPIOL pins
  are tied up.
