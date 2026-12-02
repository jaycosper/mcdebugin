# McDebugin handheld firmware

C firmware for the McDebugin handheld (the link master). Prototype target: **ST Nucleo-F429ZI**
(STM32F429ZI, Cortex-M4F, 180 MHz). The pod side is in `../fw/generic-pod`; the link between
them is specified in `../docs/pod-link-protocol.md`, product requirements in `../requirements.md`.

Status: link layer (CRC, message codec, request/response client with time-out/retry) and an echo
bring-up app. Command codes are not assigned yet (protocol spec §8).

## Layout

| Path | Contents |
|------|----------|
| `modules/<name>/` | portable C modules: `src/<name>.c`, `inc/<name>.h`, `test/test_<name>.c`, `<name>.cmake` |
| `bsp/<board>/` | board support: clocks, timebase, console, CRC unit, pod-link USART+DMA, linker script |
| `src/` | `main.c` (bring-up app), `app.cmake` (firmware image, flash target) |
| `test/support/` | `mcd_test.h` (unit-test harness), `fake_pod` (pod link model for host tests) |
| `prj/sources.cmake` | module list: a module is only built/tested once listed here |
| `scripts/` | CMake helpers, ARM toolchain file, CMSIS fetch, version header generator |

Modules:

| Module | Purpose |
|--------|---------|
| `crc32_mpeg2` | software CRC-32/MPEG-2 over words (reference; same result as the STM32 CRC unit) |
| `pod_link` | header pack/unpack, message encode/decode/validate (§2, §3) |
| `pod_client` | one-outstanding-command client: tags, time-out, retry with a new tag (§4, §5) |
| `pod_bringup` | echo bring-up tests (§7): CRC vectors, echo, random round trips, fault recovery |

Modules have no hardware dependencies: the CRC is passed in as a function and the UART is
reached through `pod_transport_t` (`pod_client.h`). So they are unit-tested on the host against
`fake_pod`, and run unchanged on the board with `bsp/nucleo_f429zi/src/pod_uart.c`.

## Build

Run from this directory. The Makefile wraps two CMake + Ninja build trees: `_build/host` (native
gcc, unit tests with address/UB sanitizers) and `_build/target` (arm-none-eabi-gcc, firmware).

```sh
make test                 # build + run all unit tests (CTest)
make test-pod_client      # one module's tests
make build                # firmware -> _build/target/handheld.elf / .bin / .hex
make flash                # program over the Nucleo's ST-LINK (OpenOCD)
make format | format-check | lint | precheck
make clean                # rm _build;  make distclean also removes .deps (fetched CMSIS)
```

Options: `GENERATOR="Unix Makefiles"` (default Ninja), `ARM_TOOLCHAIN_DIR=<dir with
arm-none-eabi-gcc>`, `SANITIZE=OFF`. They are cached in the build tree until `make clean`.

Tools: `cmake` ≥ 3.22, `ninja`, host `gcc`; for firmware `arm-none-eabi-gcc` (Arm GNU
Toolchain) and `openocd`; optional `clang-format`, `cppcheck` (their targets are no-ops when
missing). The first target configure clones CMSIS 5.9.0 and ST `cmsis_device_f4` v2.6.10 into
`.deps/` (network needed once).

```sh
sudo apt install cmake ninja-build gcc-arm-none-eabi openocd clang-format cppcheck
```

## Nucleo-F429ZI bring-up

| Signal | Pin | Nucleo connector |
|--------|-----|------------------|
| Pod link TX (USART6_TX) | PG14 | CN10 D1 |
| Pod link RX (USART6_RX, pull-up) | PG9 | CN10 D0 |
| Console (USART3, 115200 8N1) | PD8/PD9 | ST-LINK virtual COM port |

USART6 runs at exactly 10 Mbit/s (`OVER8 = 1`, PCLK2 = 90 MHz). Connecting to the pod needs
LVDS driver/receiver parts (still TBD, protocol spec §8). To check the STM32 side alone, wire
PG14 to PG9: each command comes back as its own response, so tests 1–3 and 5 pass. Test 4 then
reports FAIL, because the loopback echoes the bad messages that the pod would drop.

Open a terminal on the ST-LINK COM port. The app prints:
1. CRC unit against the spec's test vectors and against the software CRC
2. echo of the two test-vector messages
3. continuous random round trips, totals every second
4. fault recovery: bad CRC, bad marker, bad length, truncated message must get no answer, then a
   good command must work
5. round-trip latency of an 8-byte command (target ~40 µs)

LEDs: green toggles while round trips succeed, red latches on any error, blue means the clock
fell back to HSI (no 8 MHz MCO from the ST-LINK). Press B1 to rerun tests 1, 2, 4 and 5.
