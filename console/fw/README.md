# McDebugin console firmware

C firmware for the McDebugin console (the link master). Prototype target: **ST Nucleo-F429ZI**
(STM32F429ZI, Cortex-M4F, 180 MHz). Bench port under evaluation: **WeAct RP2350B core board**
(`BOARD=weact_rp2350b`, Pico SDK; pins and differences in `../docs/hw-spec.md` §5). The pod side is in `../../pod/fw`; the link between
them is specified in `../../protocol/pod-link-protocol.md`, product requirements in `../../docs/requirements.md`.

Status: link layer (CRC, message codec, request/response client with time-out/retry), typed
commands for the whole pod command set v0.2 (`../../protocol/pod-commands.md`: background tests and
loops, idle behaviours, pin levels, pin short test, signature analysis; emulation is not defined
yet), a debug command line on the console, a link bring-up app
and an LED/console hello world (`blinky`).

Protocol constants (marker, 64-word maximum payload, command codes, field layouts) come from
`../../protocol/pod_link.h`, which the pod side owns and keeps in sync with its RTL. It is included
directly, never copied or edited here.

## Layout

| Path | Contents |
|------|----------|
| `modules/<name>/` | portable C modules: `src/<name>.c`, `inc/<name>.h`, `test/test_<name>.c`, `<name>.cmake` |
| `bsp/<board>/` | board support: clocks, timebase, console, CRC unit, pod-link USART+DMA, linker script |
| `src/` | `main.c` (bring-up app), `screen_<panel>.c` (display glue, `MCD_DISPLAY`), `app.cmake` (firmware image, flash target) |
| `test/support/` | `mcd_test.h` (unit-test harness), `fake_pod` (pod link model for host tests) |
| `prj/sources.cmake` | module list: a module is only built/tested once listed here |
| `scripts/` | CMake helpers, ARM toolchain file, CMSIS fetch, version header generator |
| `tools/` | `make_update_pkg.py`: writes and lists field update packages |

Modules:

| Module | Purpose |
|--------|---------|
| `crc32_mpeg2` | software CRC-32/MPEG-2 over words (reference; same result as the STM32 CRC unit) |
| `pod_msg` | header pack/unpack, message encode/decode/validate (§2, §3) |
| `pod_client` | one-outstanding-command client: tags, time-out, retry with a new tag (§4, §5) |
| `pod_cmd` | typed v0.2 commands (status, mode, idle, pins, clock, bus config, READ/WRITE/FILL, tests and loops, pin short test, signatures, ECHO), error responses |
| `cli` | debug command line: status, mode, clock, bus, rd/wr/fill, ramtest, romcrc, loops, idle, pins, pst, sig, echo |
| `pod_bringup` | bring-up tests (§7): CRC vectors, ECHO, random round trips, fault recovery, command checks |
| `pod_power` | pod power: cable +5 V load switch, USB-C pod detect on CC (Rp/Rd), power-up/down order, fault latch |
| `display` | display interface (`display_t`: fill, 1-bit blit, flush), 5x7 font text, 1-bit page framebuffer, panel bus type |
| `st7796` | 3.5" ST7796S TFT driver (480 × 320, RGB565, direct drawing) on a `display_bus_t` |
| `ui_status` | display model: polls the pod every 0.5 s (status, clock, pins ×8, test, idle); compact status screen |
| `ui_screens` | screens on any `display_t`: menu (logo; F1 status, F2 mp), status, mp (DIP-40 pin monitor), F1-F4 key bar, incremental redraw |
| `keypad` | 5 x 6 keypad matrix (26 keys; A1-A4 arrows, A5 ESC): key map, debounce, key presses (bsp `keypad_hw.c` scans PE2-6 / PF0-5) |
| `fw_pkg` | field update package `MCDEBUG.UPD` reader: header, entries, file and entry CRCs, chunked reads |
| `pod_fwup` | pod field update over the `FW_*` commands (fw-update.md §5.2/§5.3), start-up wait for the pod application |
| `fw_bank` | console self-update on the STM32F42x's two flash banks: install into the inactive bank, BFB2, trial boot, rollback |
| `fw_update` | the whole update from a package: check, console (`fw_bank`), then pod (`pod_fwup`), text progress |
| `sd_card` | SD card protocol over a host interface: identification, SDSC/SDHC, 4-bit bus, block reads |
| `sd_spi` | bench only: SD card in SPI mode, for SPI-only microSD modules (`SD_BUS=spi`) |
| `fat_ro` | read-only FAT16/FAT32: MBR or whole-card volume, a root-directory 8.3 file, reads at any offset |

Modules have no hardware dependencies: the CRC is passed in as a function and the UART is
reached through `pod_transport_t` (`pod_client.h`). So they are unit-tested on the host against
`fake_pod` (a model of the pod's v0.2 command dispatcher), and run unchanged on the board with `bsp/nucleo_f429zi/src/pod_uart.c`.

## Build

Run from this directory. The Makefile wraps two CMake + Ninja build trees: `_build/host` (native
gcc, unit tests with address/UB sanitizers) and `_build/target` (arm-none-eabi-gcc, firmware).

```sh
make test                 # build + run all unit tests (CTest)
make test-pod_client      # one module's tests
make build                # firmware -> _build/target/{console,blinky}.elf / .bin / .hex
make flash                # program the link bring-up image through the on-board probe (J-Link)
make sim                  # command line against a fake pod in this terminal, no board needed
make flash-blinky         # program the LED/console hello world
make package              # microSD field update file _build/target/MCDEBUG.UPD (POD_IMAGE=<app.bin>)
make format | format-check | lint | precheck
make clean                # rm _build;  make distclean also removes .deps (fetched CMSIS)
make build BOARD=weact_rp2350b   # RP2350B bench port -> _build/weact_rp2350b/{console,blinky}.uf2
```

`BOARD=weact_rp2350b` builds with the Raspberry Pi Pico SDK, cloned on the first configure into
`.deps/pico_sdk-src` (or set `PICO_SDK_PATH`); the SDK also builds its own picotool for the UF2
output. Load a `.uf2` by holding BOOT while plugging in the USB-C and copying it to the RP2350
drive (`make flash BOARD=weact_rp2350b` does it with an installed picotool). Each board has its own
build tree, so both can be built side by side.

Options: `GENERATOR="Unix Makefiles"` (default Ninja), `ARM_TOOLCHAIN_DIR=<dir with
arm-none-eabi-gcc>`, `SANITIZE=OFF`, `PROBE=jlink|stlink`, `JLINK_SERIAL=<sn>`,
`DISPLAY_PANEL=st7796|none`, `POD_POWER=on|auto` (pod power mode at boot), `SD_BUS=sdio|spi`
(microSD bus; `spi` only for bench SPI-only modules). They are cached in
the build tree until `make clean` (`make flash PROBE=...` updates the cache).

Flashing: this board's on-board probe runs **SEGGER J-Link OB** firmware (USB `1366:0105`), so the
default `PROBE=jlink` uses `JLinkExe` (SEGGER J-Link Software, found on PATH or in
`/opt/SEGGER/JLink`). A probe with ST-LINK firmware needs `PROBE=stlink` (OpenOCD). The console
is the probe's virtual COM port, e.g. `/dev/serial/by-id/usb-SEGGER_J-Link_*-if00`.

Tools: `cmake` ≥ 3.22, `ninja`, host `gcc`; for firmware `arm-none-eabi-gcc` (Arm GNU
Toolchain) and SEGGER J-Link Software (or `openocd` for an ST-LINK probe); optional `clang-format`, `cppcheck` (their targets are no-ops when
missing). The first target configure clones CMSIS 5.9.0 and ST `cmsis_device_f4` v2.6.10 into
`.deps/` (network needed once).

```sh
sudo apt install cmake ninja-build gcc-arm-none-eabi libnewlib-arm-none-eabi openocd clang-format cppcheck
```

## Field update

Design: `../../pod/docs/fw-update.md` (package format §4, console sequence §5). One package file,
`MCDEBUG.UPD`, holds the console firmware and the pod application image:

```sh
tools/make_update_pkg.py -o MCDEBUG.UPD --console _build/target/console.bin \
    --pod ../../pod/fw/efinix/outflow/pod_t20_app.bin   # manifest: pod_t20_app.json beside it
tools/make_update_pkg.py --list MCDEBUG.UPD            # entries, versions, CRC check
```

The console entry's version is the CMake `project()` version (`CMakeLists.txt`) plus the git id
from `mcd_version.h` (`_build/target/generated/`, found next to the binary's build tree; or
`--console-version-header`). Bump the project version for every release: the console updates
itself whenever the version or git id differs.

Sequence (`fw_update`): check the whole package (file and entry CRCs; nothing is changed on an
error), then the console, then the pod:

- **Console** (`fw_bank`, `bsp/.../flash_bank_hw.c`). The image is linked for 0x08000000 and limited
  to one 1 MB bank. The running bank is always the one at 0x08000000: with option bit BFB2 = 1, the
  system bootloader boots Bank 2 if its first word is a stack pointer in SRAM (else Bank 1) and
  sets the bank swap (SYSCFG UFB_MODE) for it (AN2606, figure 53). Install: erase the inactive
  bank's sectors, program it (the first 8 bytes last, so a cut-short image never boots), check its
  CRC from flash, write a trial record into CCM RAM (kept across a reset; the bootloader only uses
  SRAM 0x20000000-0x20002FFF), set BFB2 to the new bank, reset. First boot of the new image: the
  independent watchdog (~33 s) runs; reaching the command line confirms the image. A second boot
  without a confirm sets BFB2 back and resets into the old image, which reports the rollback.
  `SystemInit` must set VTOR to 0x08000000 (`USER_VECT_TAB_ADDRESS`, `bsp.cmake`): booted from
  Bank 2 through the system bootloader, VTOR stays 0 and the first interrupt resets the chip. An
  image without that (0.1.0) boots from Bank 2 but resets on its first interrupt.
- **Pod** (`pod_fwup`): §5.2 exactly (the `FW_*` commands are frozen), with the §5.3 recovery
  (pod power off 0.5 s and on, then the `FW_ENTER_UPDATER` stream), progress per phase. The
  `GET_STATUS` poll after `FW_BOOT` is every 20 ms so it lands in the updater's 100 ms window after
  a fallback.

At start-up the console polls `GET_STATUS` until the pod's application answers (`pod_fwup_wait_app`,
up to 3 s; on the T20 the application answers ~1.3 s after the FPGA starts: updater load 0.5 s,
its image CRC 0.17 s, boot window 0.1 s, application load 0.5 s; the pod board adds 0.2 s) and
says so if only the updater answers (no valid application: update the pod).

On the board the package comes from a microSD card (wiring: `../docs/hw-spec.md` §3; for bench
tests with an SPI-only microSD module, `make flash SD_BUS=spi`, wiring in §3.3):

```sh
make package POD_IMAGE=<path>/pod_t20_app.bin   # -> _build/target/MCDEBUG.UPD (this build's console.bin)
```

Copy `MCDEBUG.UPD` to the root directory of a FAT32 (or FAT16) card; cards over 32 GB come
formatted exFAT and need `mkfs.fat -F 32`. Then on the console: `sd` (card, file system, file),
`update check` (what would change), `update` (install), `update force` (reinstall the same
versions). The console updates itself first when its entry differs (reset into the new firmware,
which continues with the pod from the card at boot), then the pod. A package built from the
firmware that is running has a "current" console entry, so it updates only the pod; to try the
console self-update, flash one build and package another (a different commit or `project()`
version).

Status: host-tested (`test_fw_pkg`, `test_pod_fwup` and `test_fw_update` against `fake_pod`'s
updater and configuration-flash model, `test_fw_bank` against a model of the two banks and the
bootloader's choice, `test_sd_card` against an SD card model, `test_fat_ro` against built and
`mkfs.fat`-formatted FAT16/FAT32 images). In `make sim`, `update <file> [check|force]` runs the
whole update from a package file against the fake pod. On the Nucleo (2026-12-09, SPI microSD
module, MAX 10 kit as the pod): package read and check, console self-update into Bank 2 and back
into Bank 1 (trial boot, confirm, continue with the pod), pod step "not updatable" / "current";
rollback with a `MCD_TEST_NO_CONFIRM=ON` image in Bank 2 (hang, watchdog reset after ~33 s, second
boot points BFB2 back, Bank 1 reports "did not start: rolled back").
Not yet on hardware: the SDIO driver, a Trion pod update.

Note for probe flashing: after an update into Bank 2, BFB2 = 1 and the bootloader picks the bank
at every reset, so a probe-flashed image may not be the one that runs (not checked yet). Clear
BFB2 first (STM32CubeProgrammer: `STM32_Programmer_CLI -c port=SWD -ob BFB2=0`).

## Nucleo-F429ZI bring-up

Start with `make flash-blinky`. It needs nothing attached: the LEDs chase green → blue → red
(faster while B1 is held), and the probe's COM port (115200 8N1) prints a banner and then
`hello <n> s, <cycles> cycles/s` every second. The cycle count should be ~180000000, which checks
the PLL against TIM2. First run on this board (2026-12-01): 180000000 cycles/s, clock from HSI.

| Signal | Pin | Nucleo connector |
|--------|-----|------------------|
| Pod link TX (USART6_TX) | PG14 | CN10 D1 |
| Pod link RX (USART6_RX, pull-up) | PG9 | CN10 D0 |
| Console (USART3, 115200 8N1) | PD8/PD9 | ST-LINK virtual COM port |
| Pod power: load switch EN (10 kΩ pull-down) | PE13 | CN10 D3 |
| Pod power: load switch FLT (pull-up, low = fault) | PE11 | CN10 D5 |
| Pod detect: CC1 / CC2 (ADC1, 56 kΩ Rp to 3.3 V each) | PA3 / PC0 | CN9 A0 / A1 |

USART6 runs at exactly 10 Mbit/s (`OVER8 = 1`, PCLK2 = 90 MHz). The pod dev kit (EK-10M08E144)
takes the link as a 3.3 V UART on its Arduino header: Nucleo D1 (PG14) → kit D0, kit D1 → Nucleo
D0 (PG9), GND to GND, short wires; then all bring-up tests should pass. The LVDS step (an
SN65LVDS180 on each side, Cat5e between them) and the real pod's wiring are in
`console/docs/hw-spec.md` §1.5–1.6. First run against the kit (2026-12-06, console 202f53d, pod
firmware 0.2.0 built at d084314): all bring-up tests pass, 8-byte ECHO round trip 23.0 µs,
17,200 soak and 4,096 64-word ECHOs without an error, and every command behaves as documented for
the kit (reads FF, no target power, probe 0). The console keeps 256 typed-ahead characters; more
than that, typed while a long dump prints, are dropped. To check the STM32 side alone, wire PG14 to PG9: each command comes back as itself, so the ECHO tests (1–3, 6) pass. Tests 4 and 5
then report FAIL, because the loopback echoes the bad messages and has no command dispatcher.
First loopback run on this board (2026-12-05, b472cd7): tests 1, 2 and 6 pass (8-byte ECHO
round trip 14.56 µs average), 4 and 5 fail as expected, and `soak` ran 26,000 random ECHOs with no
errors.

Pod power (`modules/pod_power`, `console/docs/hw-spec.md` §1.8): the image switches the cable +5 V
through a load switch and keeps the link driver on whenever the pod is powered (the pod has no
LVDS fail-safe). `power on` (the default at boot, `POD_POWER=on`) powers it regardless of the
cable, which suits the bench: the dev kit has its own supply and no CC wiring. `power auto`
(`POD_POWER=auto`) powers it only while a pod's Rd shows on a USB-C CC line; it needs the two 56 kΩ
Rp resistors (floating CC pins read about 1 V, which looks like a pod). `power off` turns it off;
`link off` is refused while the pod is powered. A load-switch fault turns the power off until the
next `power` mode command. The bring-up tests are skipped while the pod is off.

`make flash` (the `console` image) prints:
1. CRC unit against the spec's test vectors and against the software CRC
2. ECHO of known payloads (empty, the test-vector payload, a full 64 words)
3. random ECHO round trips (0..64 words): the `soak` command, totals every second
4. fault recovery: bad CRC, bad marker, bad length, truncated message must get no answer, then a
   good command must work
5. commands on the dev kit with no target: GET_STATUS (Z80 pod, firmware version), GET_CLOCK
   (no target clock, internal clock), READ 128 bytes (all 0xFF), unassigned code (ERR_UNKNOWN_CMD),
   background ROM_CRC of 0000-00FF (start, poll, CRC of 256 × 0xFF)
6. round-trip latency of an 8-byte command (target ~40 µs)

Then a command line takes over (`> ` prompt; `help` lists the commands). Numbers are hex (`#`
for decimal); a bus address is `[io:|m1:]addr[!]` (`!` = same address every cycle):

```
> rd 8000 40            dump 64 bytes of memory
> wr io:10 55           write port 10
> fill 8000 800 00      clear 2 KB
> ramtest 8000 87ff 2   RAM test, 2 passes (Esc or Ctrl-C stops it)
> romcrc 0 1fff         ROM signature (CRC-32/MPEG-2)
> rdloop io:40! 1       read port 40 until tstop (scope loop)
> tstat / tstop / terrs
> idle kick io:40 a5 1000  watchdog kick: write A5 to port 40 every 1000 us (decimal, k = ms)
> idle refresh 0        DRAM refresh cycles at 0000; idle off stops both
> pins                  line levels at the pod
> pst                   pin short test (needs target power)
> sig on                signature per pass of the next test/loop; sig win 10 26 = address
> romcrc 0 1fff 3         window; then: sig (HP 4-character form, stable/unstable)
> sig
> bringup | soak | stats | link [on|off] | rate [pins|status|echo]
> power auto            pod power: auto (USB-C pod detect), on, off; "power" shows EN, FLT, CC
> screen z80            display: Z80 pin monitor (screen home: status)
> lcd test              TFT colour bars (lcd rotate/bgr/invert/init)
> pod fake              switch to the on-chip fake pod (demo data); pod real switches back
> pod fault stuck0 08   fake pod only: inject a target fault (stuck0/stuck1 m, addrmask m,
                        flaky a, low/high line, short line line, clear); pod reset reloads
> pod power off         fake pod only: target supply (on/off/mV); pod probe d3 = what the
                        probe touches (low, high, dN, aN)
```

The fake pod is `test/support/fake_pod.c` with demo contents (`src/demo_pod.h`): a "ROM" at
0000-1FFF (reset stub, ASCII banner at 0010), zeroed "RAM" at 8000-87FF, I/O ports 10-13 =
12 34 56 78, FF elsewhere; target power on, probe on D0. Its time follows real time while the
command line waits, so background loops and watchdog kicks run; timings it reports are not real.

Without a board, `make sim` runs the same command line in your terminal against the same fake
pod (`src/pod_sim.c`; Ctrl-D or `quit` exits). It also takes commands from a pipe:
`printf 'rd 0 40\nromcrc 0 1fff 1\n' | _build/host/pod_sim`.

### Status display (3.5" TFT)

A 3.5" 480 × 320 ST7796S TFT on SPI1 shows the connection state and pod status; wiring in
`console/docs/hw-spec.md` §2.4 (signals on CN7, module VCC from +5 V on CN8). The panel sits behind a
driver interface and is chosen at build time (`make build DISPLAY_PANEL=st7796|none`, default
st7796); layering and how to add a
panel: `console/docs/display.md`. Between commands the board sends GET_STATUS
every 0.5 s and redraws (nothing is printed; `stats` counts these sends too). The title bar reads
CONNECTED, NO POD (time-out), LINK ERROR (bad or error response), LINK OFF (`link off`), POD OFF
(pod power off, or no pod on the USB-C cable in `power auto`), PWR FAULT (load switch fault) or WAITING,
then `real` or `fake`; below it come the pod type and firmware, mode, clock source, target +5 V,
and the pod's link error count (counted from the end of the last bring-up run, whose fault tests
make the pod drop 4 commands on purpose; `status` says "since bring-up"). While the pod is not answering, the rows show the result, how long
since the last answer, the failure count and a hint. The screen is not updated while a long command
(soak, a waiting test) runs. `lcd` shows the panel, its settings and the poll counts, `lcd help` its options:
`lcd rotate 0-3`, `lcd bgr on|off`, `lcd invert on|off`, `lcd test` (colour bars) and
`lcd init <kHz>` (restart the panel at a slower SPI clock). `lcd` in `make sim` draws the same
screen in the terminal. First run (2026-12-06, on the since-retired Nokia 5110): polling ran at 2 Hz
against the dev-kit pod with no failures, followed `link off` / `link on`, and showed NO POD
while the kit's FPGA was unconfigured, then CONNECTED again after reprogramming.

LEDs: green toggles on soak round trips and successful commands, red latches on any error, blue
means the clock fell back to HSI (no 8 MHz MCO from the probe; J-Link OB firmware does not provide
it, so expect blue on this board). `bringup` reruns tests 1, 2 and 4–6; B1 switches the display screen (home ↔ z80).
