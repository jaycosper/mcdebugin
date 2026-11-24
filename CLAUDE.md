# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project

McDebugin is a hand-held, stand-alone alternative to the Fluke 9010A Micro-System Troubleshooter (see `requirements.md` for product requirements: target CPUs Z80/6502/6809, keypad/display, RAM/ROM tests, signature analysis, etc.). The only code so far is FPGA firmware for the **pod** in `fw/generic-pod/`: SystemVerilog targeting an Intel/Altera **MAX 10 (10M08SAE144C8GES, EK-10M08E144 dev kit)**, built with Quartus Lite. The pod talks to the main unit over a serial LVDS link ("Emulation Option #2" in `requirements.md`).

## Commands

All commands run from `fw/generic-pod/`. The top-level `Makefile` (plus `scripts/project.mk`) wraps a CMake build in `_build/`; many finer-grained targets exist only inside `_build/`.

```sh
make compile        # cmake configure + version pkg + full Quartus compile -> _build/output_files/top.sof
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

Required tools on PATH: `verilator` (sim + lint, run with `--timing --trace --main`), `verible-verilog-lint`, `verible-verilog-format`, `svlint` (**≥ 0.9** — `.svlint.toml` uses the 0.9 `[textrules]`/`[syntaxrules]` format, which older versions silently ignore; the snap needs `latest/edge` and the `removable-media` connection to read `/mnt`), `tclsh`, and Quartus (`quartus_sh`/`quartus_pgm`/`quartus_pfg`). `scripts/FindQuartus.cmake` picks by `QUARTUS_MODE` (`AUTO` default: native under `/opt/altera/*`, `/opt/intelFPGA/*`, `$QUARTUS_ROOTDIR`, else container; `NATIVE`; `CONTAINER`). Container mode wraps each tool with `scripts/quartus-container.sh` (runs as the calling user, mounts the project at the same absolute path so the absolute paths in `_build/*.f` and the Tcl args resolve, passes `/dev/bus/usb`, finds the tool under `/opt/*/quartus/bin` if not on PATH). Default image `chriz2600/quartus-lite:23.1.1` (Lite; Altera's `quartus-std` images need a license). Make passes `QUARTUS_MODE`, `QUARTUS_IMAGE`, `CONTAINER_ENGINE`, `QUARTUS_LICENSE` through to CMake; they're cached in `_build` until `make clean`. The `QUARTUS_*_EXECUTABLE` variables are command lists, so use them unquoted in `COMMAND`. CMake configure fails hard if a linter/formatter is missing.

## Build system architecture

- `CMakeLists.txt` includes `prj/sources.cmake`, which `include()`s each `modules/<name>/<name>.cmake`, `ip/ip.cmake`, and `src/top.cmake`. **A new module is not built, linted, simulated, or synthesized until it is added to `prj/sources.cmake`** (e.g. `protocol_lvds` and `module_template` are present on disk but not included).
- Each module `.cmake` (copy `modules/module_template/`) sets `SOURCES` and `MODULE_SIM_TESTBENCH`, then calls `create_module_targets()` from `scripts/generic-module.cmake`. That function generates the per-module lint/format/sim targets and appends the sources to `GLOBAL_SOURCES`. Module name is derived from the `.cmake` filename; layout is `src/<name>.sv` and `sim/tb_<name>.sv`.
- Modules that use the shared package must list `${INCLUDE_DIR}/protocol_pkg.sv` first in `SOURCES` (Verilator needs package order).
- Modules that instantiate submodules or vendor IP pass them via `SIM_SOURCES` to `create_module_targets()`. These go to the testbench build and the verilator lint (with `--top-module`) so instances resolve; they are not formatted, verible/sv-linted, or synthesized. `top` uses `ip/main_pll/main_pll_bb.v` (Quartus black box) for the PLL. Per-module tool flags go in `MODULE_LINT_OPTIONS` / `MODULE_FORMAT_OPTIONS` (format options are applied after the global flagfile, so they can override it). Third-party `v8b10b` is excluded from svlint (`exclude_paths` in `.svlint.toml`) and formatted with `--failsafe_success=true`. Behavioral models of the `ip/` blocks (soft LVDS, dual-clock FIFOs) live in `sim/models/`; `sim-pod_protocol` is the end-to-end link test (two `pod_protocol` instances cross-wired). Quartus is optional at configure time — without it only `compile`/`program` are missing.
- At configure time CMake writes `_build/top-src-generated.f` (all `GLOBAL_SOURCES`) and `_build/top-ip-generated.f` (`.qip` files from `ip/ip.cmake`). `prj/top.tcl` reads these lists to create the Quartus project; device, pin assignments, and SDC path (`prj/top.sdc`) all live in `prj/top.tcl`. Vendor IP in `ip/` is Quartus-generated (MegaWizard/Platform Designer) — regenerate rather than hand-edit.
- `make version` runs `scripts/version.tcl`, which templates `inc/version_pkg.sv` into `inc/auto_version_pkg.sv` (git-ignored) with the git short SHA and clean/dirty state.

## RTL architecture

`src/top.sv` instantiates `main_pll` (125 MHz `sys_clk`, 25 MHz LVDS frame clock), switch debouncers, and `pod_protocol`, currently with a loopback state machine that echoes each received command as the response.

`modules/pod_protocol` is the link stack, spanning two clock domains (frame clock ↔ sys_clk) via Quartus dual-clock FIFOs:

- **In-bound:** `lvds_rxtx` (soft-LVDS + 8b10b decode, auto-aligns and asserts `link_locked`) → `stream_decoder` → `ib_xclk_fifo` → `msg_decoder` → `o_cmd`/`o_cmd_valid`, handshaked with `i_cmd_complete`.
- **Link recovery:** `lvds_rxtx` drops lock and re-aligns after `pLOL_ERRORS` 8b10b symbol errors within `pLOL_WINDOW` symbols. `stream_decoder` writes only while locked, writes errored in-burst symbols (keeps message length), and pads a burst that ends mid-word with zero bytes so the 8→32 FIFO stays word-aligned. `msg_decoder` drops a partial message after `pWORD_TIMEOUT` sys_clk with no word, then hunts for the header marker; a truncated message followed by back-to-back traffic can still swallow up to its declared length before the CRC check rejects it.
- **Out-bound:** `i_rsp`/`i_rsp_ready` → `msg_encoder` → `ob_xclk_fifo` → `stream_encoder` → `lvds_rxtx` (8b10b encode, `v8b10b` third-party module).

Protocol definitions live in `inc/protocol_pkg.sv`: K28.5 is the idle/sync symbol, K28.1 marks message start; a message is a `header_t` (marker `0xA5`, payload length, tag, cmd/rsp code) + up to `pMAX_PAYLOAD_DW` 32-bit payload words + CRC-32 (poly `0x04C11DB7`), carried as the packed `cmd_rsp_t`. The system side handles one command/response at a time.

## Conventions

- Files begin with `` `default_nettype none `` and end with `` `default_nettype wire ``; ports use `i_`/`o_` prefixes, active-low resets `_n`, parameters `p`/`lp` prefixes, instances `u_`, generate blocks `g_`.
- Code must pass verible-lint (`scripts/sv-lint.rules`) and svlint (`scripts/.svlint.toml`) and be formatted with `scripts/sv-format.rules`.
- Testbenches run under Verilator with `--timing` and include a timeout counter so a stalled sim terminates.
