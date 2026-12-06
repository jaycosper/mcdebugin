# Efinix Trion trial compile

A trial port of the pod to an Efinix **Trion T13F169** (12,828 LEs, 169-ball FBGA), to measure logic,
memory and Fmax with Efinity before deciding on a cheaper FPGA than the MAX 10 10M16. This is not a
board design and is not part of the CMake build.

| File | What |
|------|------|
| `src/top_efx.sv` | Trial top level: `top_pod.sv` adapted to Trion, plus a T80pa core |
| `files.f` | Source list (paths relative to `fw/generic-pod/`) |
| `fetch_t80.sh` | Downloads T80pa (MiSTer, VHDL) at a pinned commit into `_ext/T80` (git-ignored) |
| `make_project.py` | Writes the Efinity project `pod_t13.xml` (git-ignored, absolute paths) |
| `pod_t13.sdc` | 125 MHz `sys_clk`, T80 multicycle, false paths on the asynchronous pins |
| `run.sh` | All of the above, then `efx_run.py pod_t13.xml --flow compile` |
| `lint/T80pa_stub.sv` | T80pa port stub, only for Verilator lint of `top_efx.sv` |

## Running it

1. Install Efinity (free; download from the Efinix Support Center, which needs a free account). Linux
   is supported. Then `source <efinity>/bin/setup.sh`, which sets `EFINITY_HOME` and puts
   `efx_run.py` on the PATH.
2. From `fw/generic-pod/`: `efinix/run.sh`. For the T20: `efinix/run.sh --device T20F169 --name pod_t20`.
3. Results go to `efinix/outflow/`: resources (`*.res.csv` / `*.place.rpt`) and timing (`*.timing.rpt`).

`make_project.py` writes Efinity's project XML from what that format looks like in Efinity 2023–2024,
not from a file saved by Efinity itself. If `efx_run.py` rejects it, use the GUI fallback once and
compare the saved project with ours:

- **GUI fallback:** `efinity &`, then File → New Project.
  - Family Trion, device T13F169, timing model C4.
  - Add the files of `files.f` in order (packages first), with top module `top_efx`, Verilog
    version SystemVerilog 2009 and VHDL 2008.
  - Add `pod_t13.sdc`, then Compile.

## What differs from `top_pod.sv`

- **No tri-states in the Trion core.** Every target pin is three core ports, `<pin>_in` / `_out` /
  `_oe`. The Interface Designer joins them into one bidirectional GPIO (Efinix's convention).
- **PLL:** configured in the Interface Designer, not the RTL. `i_sys_clk` (125 MHz) and
  `i_pll_locked` are core inputs. Trion PLLs take their reference from a dedicated `PLL_CLKIN` pin.
- **LVDS link and probe:** Interface Designer LVDS RX/TX blocks (if the T13F169's bank has them; check
  the pinout) or single-ended GPIO with external transceivers. The core sees one-bit signals.
- **No ADC:** `i_tgt_pwr_comp` comes from an external comparator on the target +5 V. Power good needs
  it high for 10 ms, as `tgt_power` does. GET_STATUS reports 0 mV. A real board would add a small
  SPI/I²C ADC for the mV reading.
- **I/O registers:** in `top_pod` these are Quartus `FAST_*_REGISTER` settings. On Trion they are GPIO
  register options in the Interface Designer; for the trial the core registers stay in the fabric.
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

A MAX 10 LE and a Trion XLR cell are both one 4-input LUT plus a register, so the Efinity count should
land near 8,200 LEs: about 64 % of a T13 and 42 % of a T20. The open question for Trion is Fmax
at 125 MHz. If it misses, `sys_clk` = 100 MHz also works: the UART bit timer is fractional, and
`docs/clocking.md` needs the target-edge lockout rescaled.
