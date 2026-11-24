# generic-pod FPGA firmware

SystemVerilog for the McDebugin pod: Intel/Altera MAX 10 (10M08SAE144C8GES on the
EK-10M08E144 dev kit), built with Quartus Lite. The pod talks to the main unit over a
single-lane soft-LVDS link (8b10b, 250 Mbps) carrying CRC-protected command/response
messages. See `../../requirements.md` for the product requirements.

## Layout

| Path | Contents |
|------|----------|
| `src/` | `top.sv` (PLL, switch debouncers, `pod_protocol` with an echo loopback) |
| `modules/<name>/` | one module each: `src/<name>.sv`, `sim/tb_<name>.sv`, `<name>.cmake` |
| `inc/` | `protocol_pkg.sv` (link/message types, CRC), `version_pkg.sv` template |
| `ip/` | Quartus-generated IP (PLL, soft LVDS, cross-clock FIFOs) — regenerate, don't hand-edit |
| `sim/models/` | sim-only behavioral models of the `ip/` blocks so Verilator can run the full link |
| `prj/` | `sources.cmake` (module list), `top.tcl` (device, pins), `top.sdc` |
| `scripts/` | CMake helpers, lint/format rule files, version script |

## Build

Run from this directory. The Makefile wraps a CMake build in `_build/`.

```sh
make compile     # full Quartus compile -> _build/output_files/top.sof
make program     # program the .sof over USB-Blaster
make sim         # run every module testbench (Verilator)
make lint        # verible-lint + svlint;  make verilator-lint for verilator --lint-only
make format      # verible-verilog-format in place
make precheck    # version + format + lint
make clean
```

Per-module targets (after `make init-project`), from `_build/`:

```sh
make sim-<module>      # e.g. make sim-pod_protocol (end-to-end link test)
make lint-<module> | vlint-<module> | svlint-<module> | format-<module>
```

Tools: `verilator` (5.x, `--timing`), `verible-verilog-lint`, `verible-verilog-format`,
`svlint`, `tclsh`, `cmake`. Quartus (`quartus_sh`) is only needed for `compile`/`program`;
without it CMake prints a warning and the sim/lint targets still work.

## Adding a module

Copy `modules/module_template/`, rename, and add an `include()` to `prj/sources.cmake` —
a module that isn't listed there is not linted, simulated, or synthesized. List
`${INCLUDE_DIR}/protocol_pkg.sv` first in `SOURCES` if the module uses the package.
Testbenches that need submodules or IP models list them in `SIM_SOURCES`
(see `modules/pod_protocol/pod_protocol.cmake`).
