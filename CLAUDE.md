# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project

McDebugin is a hand-held, stand-alone alternative to the Fluke 9010A Micro-System Troubleshooter (see `requirements.md` for product requirements: target CPUs Z80/6502/6809, keypad/display, RAM/ROM tests, signature analysis, etc.). The only code so far is FPGA firmware for the **pod** in `fw/generic-pod/`: SystemVerilog targeting an Intel/Altera **MAX 10 (10M08SAE144C8GES, EK-10M08E144 dev kit)**, built with Quartus Lite. The pod talks to the handheld (STM32 master) over a 10 Mbit/s UART carried on LVDS pairs ("Emulation Option #2" and §6 in `requirements.md`). Pod clocking/bus-timing design: `fw/generic-pod/docs/clocking.md`. Pod board parts/BOM and hardware decisions: `fw/generic-pod/docs/pod-hardware.md`; FPGA (10M16SAU169) ball map: `fw/generic-pod/docs/pod-pinout.md`, pin file `prj/pins_pod_u169.tcl` (used by `BOARD=pod`).

## Commands

All commands run from `fw/generic-pod/`. The top-level `Makefile` (plus `scripts/project.mk`) wraps a CMake build in `_build/`; many finer-grained targets exist only inside `_build/`.

```sh
make compile        # cmake configure + version pkg + full Quartus compile -> _build/output_files/top.sof
make compile BOARD=pod   # pod board (top_pod, 10M16SAU169) instead of the dev kit; BOARD is cached in _build
make program        # program .sof over USB-Blaster JTAG
make sim            # run every module testbench (Verilator)
make lint           # verible-lint + sv-lint (svlint); `make verilator-lint` for verilator --lint-only
make format         # verible-verilog-format in place, rules in scripts/sv-format.rules
make precheck       # version + format + lint
make clean          # rm -rf _build and inc/auto_version_pkg.sv
```

Per-module targets (after `make init-project`), run from `_build/`:

```sh
cd _build && make sim-<module>        # e.g. make sim-msg_decoder — runs one testbench
cd _build && make clean-sim-<module>
cd _build && make lint-<module> | vlint-<module> | svlint-<module> | format-<module>
cd _build && make project_files       # generate top.qsf/.qpf only, no compile
```

Required tools on PATH: `verilator` (sim + lint, run with `--timing --trace --main`), `verible-verilog-lint`, `verible-verilog-format`, `svlint` (**≥ 0.9** — `.svlint.toml` uses the 0.9 `[textrules]`/`[syntaxrules]` format, which older versions silently ignore; the snap needs `latest/edge` and the `removable-media` connection to read `/mnt`), `tclsh`, and Quartus (`quartus_sh`/`quartus_pgm`/`quartus_pfg`). `scripts/FindQuartus.cmake` picks by `QUARTUS_MODE` (`AUTO` default: native under `/opt/altera/*`, `/opt/intelFPGA/*`, `$QUARTUS_ROOTDIR`, else container; `NATIVE`; `CONTAINER`). Container mode wraps each tool with `scripts/quartus-container.sh` (runs as the calling user, mounts the project at the same absolute path so the absolute paths in `_build/*.f` and the Tcl args resolve, passes `/dev/bus/usb`, finds the tool under `/opt/*/quartus/bin` if not on PATH). Default image `chriz2600/quartus-lite:23.1.1` (Lite; Altera's `quartus-std` images need a license). Make passes `QUARTUS_MODE`, `QUARTUS_IMAGE`, `CONTAINER_ENGINE`, `QUARTUS_LICENSE`, `BOARD` through to CMake; they're cached in `_build` until `make clean`. The `QUARTUS_*_EXECUTABLE` variables are command lists, so use them unquoted in `COMMAND`. CMake configure fails hard if a linter/formatter is missing.

## Build system architecture

- `CMakeLists.txt` includes `prj/sources.cmake`, which `include()`s each `modules/<name>/<name>.cmake`, `ip/ip.cmake`, `src/top.cmake`, `src/top_pod.cmake` and, last, `src/quartus.cmake` (the Quartus flow for the selected `BOARD`). **A new module is not built, linted, simulated, or synthesized until it is added to `prj/sources.cmake`** (e.g. `protocol_lvds` and `module_template` are present on disk but not included).
- Each module `.cmake` (copy `modules/module_template/`) sets `SOURCES` and `MODULE_SIM_TESTBENCH`, then calls `create_module_targets()` from `scripts/generic-module.cmake`. That function generates the per-module lint/format/sim targets and appends the sources to `GLOBAL_SOURCES`. Module name is derived from the `.cmake` filename; layout is `src/<name>.sv` and `sim/tb_<name>.sv`.
- Modules that use the shared package must list `${INCLUDE_DIR}/protocol_pkg.sv` first in `SOURCES` (Verilator needs package order).
- Modules that instantiate submodules or vendor IP pass them via `SIM_SOURCES` to `create_module_targets()`. These go to the testbench build and the verilator lint (with `--top-module`) so instances resolve; they are not formatted, verible/sv-linted, or synthesized. `top`/`top_pod` use `ip/main_pll/main_pll_bb.v` and `ip/tgt_adc/tgt_adc_bb.v` (black boxes) for the PLL and ADC. Per-module tool flags go in `MODULE_LINT_OPTIONS` / `MODULE_FORMAT_OPTIONS` (format options are applied after the global flagfile, so they can override it). `sim-pod_protocol` is the end-to-end link test (a host-side `uart_phy` at +2 % baud against `pod_protocol` with the echo loopback). Quartus is optional at configure time — without it only `compile`/`program` are missing.
- At configure time CMake writes `_build/top-src-generated.f` (all `GLOBAL_SOURCES`) and `_build/top-ip-generated.f` (`.qip` files from `ip/ip.cmake`). `prj/top.tcl` reads these lists to create the Quartus project (always named `top`); its `--board` argument picks device, top-level entity, pins and SDC: `devkit` = `top` / 10M08SAE144 / `prj/top.sdc` with pins inline, `pod` = `top_pod` / 10M16SAU169C8G / `prj/top_pod.sdc` with `prj/pins_pod_u169.tcl`. Vendor IP in `ip/` is Quartus-generated (MegaWizard/Platform Designer) — regenerate rather than hand-edit; `ip/README.md` has the settings and the `ip-generate` command (the container can't run `qmegawiz`, so `main_pll`'s last change was a documented parameter edit). `tgt_adc.qip` is added to the Quartus project only for `BOARD=pod`; the Modular ADC IP embeds the device, so regenerate it if the pod part changes. Files that `top.tcl` sources (the pod pin file) are `TCL_DEPENDS` of the project step, so editing them regenerates the project.
- `make version` runs `scripts/version.tcl`, which templates `inc/version_pkg.sv` into `inc/auto_version_pkg.sv` (git-ignored) with the 7-digit git short SHA and clean/dirty state, rewriting it only when it changes. Both tops list `auto_version_pkg.sv` in `SOURCES` and feed `lpFW_VERSION`/`lpGIT_ID` to GET_STATUS; compile, sim, lint and format depend on `make version`.

## RTL architecture

`main_pll`: 50 MHz in, `c0` = 10 MHz ADC clock (the MAX 10 ADC can only be clocked from counter C0), `c1` = 125 MHz `sys_clk`. `src/top.sv` (dev kit) instantiates `main_pll` (`c0` unused), switch debouncers, and `pod_core`. The dev kit has no target connector, so the target CLK is tied low (the pod runs on its internal clock), data in is `0xFF`, and the bus outputs are unused (Quartus prunes the target logic).

`src/top_pod.sv` (pod board) adds the target pins: `pod_core` plus `tgt_xlat` (break-before-make DIR/OE_n sequencing of the five SN74LVC245A translators; the data group turns around for each write) and one I/O-cell register stage on every target-bound output, output enable and translator control. The first input flops (`tgt_clock`'s CLK register, `z80_bus`'s sample history `hist[0]`) take the pins directly and are the I/O-cell input registers; `pins_pod_u169.tcl` sets `FAST_*_REGISTER`, and the Fitter pin tables confirm the packing. `ip/tgt_adc` (Modular ADC, control-core-only streams) + `modules/tgt_power` measure the target +5 V on ANAIN1 (16-sample average → mV, power good ≥ 4.5 V for 10 ms, off < 4.25 V); power good enables `tgt_xlat`, and mV/power good go to GET_STATUS word 2. With the ADC in use Quartus reserves all bank-1A `ADC1IN` balls, so bank 1A has no user I/O; critical warning 16248 (I/O near ADC pins) is expected and accepted (`docs/pod-pinout.md`).

`modules/pod_core` wires the pod together, all in `sys_clk`: `pod_protocol` (link, below) → `pod_cmd` (command dispatcher for `docs/pod-commands.md`) → `z80_bus` (test-mode Z80 machine cycles), clocked by enables from `tgt_clock` (target CLK edge detect, internal NCO, AUTO fallback, clock monitor; design in `docs/clocking.md`). `pod_test` runs RAM test / ROM CRC / read and write loops in the background; while it is busy `pod_cmd` answers bus commands with `ERR_BUSY`. `z80_bus` has three masters, arbitrated in `pod_core`: `pod_test` (while busy) > `pod_cmd` (while a command is in progress, `o_active`) > `pod_idle` (watchdog kick / DRAM refresh M1 cycles, TEST mode with nothing else going on). An owner FIFO tags every accepted request, so each `o_done` goes only to its master and the cycle in flight is known. `pod_sig` (signature analysis) samples the probe at `z80_bus`'s per-cycle `o_sample` strobe for test-owned cycles; windows follow `pod_test`'s `o_pass_end`. `pin_test` (PIN_SHORT_TEST) drives patterns through the translators and reads the floating lines back: it overrides the target pin values and the four output groups' `tgt_xlat` direction in `top_pod` (`o_pt_*`) and waits on `tgt_xlat`'s `o_ready`. `pod_core` 2-flop-samples all pin pads for GET_PINS and the pin test, and keeps per-line activity for GET_PINS (changed since the last GET_PINS, within `pPIN_ACT_CYCLES` = 1 s, two half-window banks cleared on `pod_cmd`'s `o_pins_snap`). `sim-pod_core` is the end-to-end test (host UART + target board model, including `tgt_xlat` and a floating-line model with stuck/short faults); `pod_test`, `pod_idle`, `pod_sig` and `pin_test` have no own testbench. Command/test constants are in `protocol_pkg` and mirrored for the handheld in `fw/common/pod_link.h`; `docs/pod-commands.md` is the full command/response spec for the STM32 side.

`modules/pod_protocol` is the link stack, entirely in the `sys_clk` domain:

- **`uart_phy`:** 8N1, fixed-point bit timer (125 MHz / 10 Mbit/s = 12.5 clocks per bit), receiver re-syncs on every start edge and rejects short glitches; `o_rx_idle` pulses after `pIDLE_BITS` (40) idle bit times and is the message boundary.
- **In-bound:** `uart_phy` → `msg_decoder` (bytes → words LSB-first, payload into an M9K) → `o_cmd_hdr`/`o_cmd_valid` + RAM read port (`i_cmd_rd_addr` → `o_cmd_rd_data`, 1-cycle latency), held until `i_cmd_complete`. Messages may be back to back (length from header); line idle aborts a partial message; a bad marker/oversize length discards until idle; a command arriving while `o_cmd_valid` is still set is skipped by length and counted.
- **Out-bound:** system writes the payload via `i_rsp_wr_*`, then pulses `i_rsp_ready` with `i_rsp_hdr` (latched; marker forced to `0xA5`) → `msg_encoder` (payload from an M9K) → `uart_phy`, no gaps inside a message; `o_rsp_sent` pulses when done (also for a rejected oversize response, which sends nothing).
- Both codecs register each word for the CRC and add its bytes one per clock over the next 4 cycles (CRC final 5 clocks after the word); this relies on words being ≥ 5 clocks apart, which the UART guarantees.

Protocol definitions live in `inc/protocol_pkg.sv`: a message is a `header_t` (marker `0xA5`, payload length in words, tag, cmd/rsp code) + up to `pMAX_PAYLOAD_DW` 32-bit payload words + CRC-32/MPEG-2 (poly `0x04C11DB7`, init all-ones, MSB-first per word, no reflect/xorout — matches the STM32 F4 CRC unit). Words go on the wire LSB byte first. `cmd_rsp_t` is a testbench convenience only. The system side handles one command/response at a time.

## Conventions

- Files begin with `` `default_nettype none `` and end with `` `default_nettype wire ``; ports use `i_`/`o_` prefixes, active-low resets `_n`, parameters `p`/`lp` prefixes, instances `u_`, generate blocks `g_`.
- Code must pass verible-lint (`scripts/sv-lint.rules`) and svlint (`scripts/.svlint.toml`) and be formatted with `scripts/sv-format.rules`.
- Testbenches run under Verilator with `--timing` and include a timeout counter so a stalled sim terminates.
- Quartus 23.1 (Lite) rejects some SystemVerilog that Verilator and the linters accept: declare enum/struct-typed (typedef) input ports as `input var <type> name` (Quartus rejects `input wire <type>`; Efinity rejects plain `input <type>` under `default_nettype none`), don't use `inside`, declare `genvar` outside the `for` inside `generate`/`endgenerate` (not `for (genvar ...)`), and import several packages in a module header with one `import a::*, b::*;`. Run `make compile` (and `make compile BOARD=pod`) after RTL changes, not just `make sim`. `fw/generic-pod/efinix/` holds an Efinix Trion T13F169I4 port (`top_efx.sv` + T80pa; pins/PLL/LVDS/I/O registers generated by `make_peri.py` through the Interface Designer Python API; `EFINITY_HOME=<efinity>/2026.2 efinix/run.sh`, results in `efinix/README.md`).
- Quartus maps shift registers (e.g. an input sample history) to M9K `altshift_taps`, which bypasses I/O-cell registers; mark such registers `(* altera_attribute = "-name AUTO_SHIFT_REGISTER_RECOGNITION OFF" *)`. An I/O-cell input register can't have a synchronous reset.
- Verilator 5.032 quirks: a queue declared locally in an `automatic` function keeps its contents between calls (call `.delete()` first); a `//` comment whose first word is "Verilator" is parsed as a directive.
