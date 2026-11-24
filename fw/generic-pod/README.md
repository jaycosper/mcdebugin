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
`svlint` (≥ 0.9), `tclsh`, `cmake`. Quartus is only needed for `compile`/`program`;
without it CMake prints a warning and the sim/lint targets still work.

### Quartus: native or container

`compile`/`program` use a native Quartus install if one is found (`/opt/altera/*`,
`/opt/intelFPGA/*`, or `$QUARTUS_ROOTDIR`), otherwise a container image via
`scripts/quartus-container.sh`. The container runs as your user with the project
mounted at the same absolute path, so generated files in `_build/` stay yours.

```sh
make compile QUARTUS_MODE=container      # or native / auto (default); remembered until make clean
make compile QUARTUS_IMAGE=<image>       # default chriz2600/quartus-lite:23.1.1 (Lite, MAX 10)
make compile CONTAINER_ENGINE=podman     # default docker
make compile QUARTUS_LICENSE=<file|port@server>   # only for Standard/Pro images
```

The image must already be pulled (`docker pull chriz2600/quartus-lite:23.1.1`); CMake
won't start a multi-GB download. Altera's own `alterafpga/quartus-std` images are
Standard Edition and need a license even for MAX 10.

For `make program` from the container, the host must let your user open the
USB-Blaster. Add a udev rule, e.g. `/etc/udev/rules.d/51-usbblaster.rules`:

```
SUBSYSTEM=="usb", ATTR{idVendor}=="09fb", ATTR{idProduct}=="6001|6002|6003|6010|6810", MODE="0666"
```

then `sudo udevadm control --reload-rules && sudo udevadm trigger` and replug.

## Adding a module

Copy `modules/module_template/`, rename, and add an `include()` to `prj/sources.cmake` —
a module that isn't listed there is not linted, simulated, or synthesized. List
`${INCLUDE_DIR}/protocol_pkg.sv` first in `SOURCES` if the module uses the package.
Testbenches that need submodules or IP models list them in `SIM_SOURCES`
(see `modules/pod_protocol/pod_protocol.cmake`).
