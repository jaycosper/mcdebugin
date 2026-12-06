# CLAUDE.md (handheld)

STM32 firmware for the McDebugin handheld, the link master. See `README.md` for layout, build commands and bring-up. Link spec: `../docs/pod-link-protocol.md`; command set: `../docs/pod-commands.md`. Where they and the pod sources (`../fw/generic-pod/`) disagree, the pod sources are authoritative.

Protocol constants come from `../fw/common/pod_link.h` (owned by the pod side; the `pod_defs` CMake target). Include it; never copy constants from it or redefine them. The handheld's own names avoid it: results are `pod_result_t`/`POD_RES_*`, whereas `POD_ERR_*` are the pod's error codes from that header.

## Working rules

- Another agent owns `../fw/` and works in a separate worktree. From here, treat `../fw/` (including `fw/common/`), `../docs/` and `../requirements.md` as read-only. Report protocol changes to the user instead of editing them.
- Branches: the pod agent works on `z80-dev` in the main checkout; handheld work happens in this worktree on its own branch, started from `z80-dev`. Pick up pod changes with `git fetch origin` and `git merge origin/z80-dev` (or `origin/main` once they are merged there). PRs into main are rebase-merged, so commit IDs change: never merge an old pre-rebase handheld branch back in, as that brings the old FPGA commits back.
- Stage explicit paths (`git add handheld/...`), never `-A` or `-a`.

## Commands (from `handheld/`)

```sh
make test                 # host unit tests (CTest, ASan/UBSan)
make test-<module>        # one module
make build                # firmware: _build/target/handheld.elf (link bring-up), blinky.elf (LED hello world)
make flash                # JLinkExe via the on-board J-Link OB (handheld); make flash-blinky; PROBE=stlink -> OpenOCD
make precheck             # format-check + lint + test
```

`GENERATOR="Unix Makefiles"` if ninja is missing. `ARM_TOOLCHAIN_DIR=<bin>` if arm-none-eabi-gcc is not on PATH. A configured tree keeps its options until `make clean`.

## Architecture

- `modules/<name>/` are portable C11, with no hardware access and no dynamic allocation. Each one has `<name>.cmake` (copy an existing one), which calls `create_module_targets()` (`scripts/generic-module.cmake`) to create the library and the `test_<name>`, `test-<name>`, `format-<name>` and `lint-<name>` targets. **A module is not built until it is listed in `prj/sources.cmake`.**
- Hardware is injected. The CRC is a `pod_crc_fn`: `crc_hw_words` on target, `crc32_mpeg2_words` on host. Link I/O goes through `pod_transport_t`: `bsp/<board>/src/pod_uart.c` on target, `test/support/fake_pod.c` on host. `fake_pod` models the pod's silent-drop rules and its v0.1 command dispatcher, and has fault injection. When the pod adds or changes commands, update `fake_pod` to match `fw/generic-pod/modules/pod_cmd`. Simulated time advances by `tick_us` on each `now_us()` call, so blocking loops terminate.
- Display: `ui_status` is the model (polls the pod), `ui_screens` draws the screens from it (`screen home|z80`); preview with `make sim` + `lcd ppm <file>`. `main.c` sees only `src/screen.h` and `display_t`. Panels are driver modules over `display_bus_t`, selected by `MCD_DISPLAY` (`src/screen_<name>.c`). Screens draw in RGB565 and overwrite every pixel with no clear first, so direct-drawing TFTs do not flicker. See `docs/display.md`.
- Unit tests use `test/support/mcd_test.h` (`RUN_TEST`, `TEST_ASSERT_*`, `return TEST_REPORT();`). There are no external test dependencies.
- `bsp/<board>/` holds register-level CMSIS code (no HAL). It is built as OBJECT libraries so its strong IRQ handlers override the startup file's weak ones. CMSIS and ST device files are fetched into `.deps/` by `scripts/cmsis.cmake`.
- Target builds select the board through `MCD_PLATFORM`, which `scripts/toolchain-arm-none-eabi.cmake` sets. Host builds use `MCD_PLATFORM=host` and build only the modules and tests.
- Nucleo-F429ZI runs SYSCLK 180 MHz and PCLK2 90 MHz. USART6 (PG14 TX, PG9 RX) runs at 10 Mbit/s with OVER8. DMA2 Stream6 Ch5 handles TX and Stream1 Ch5 handles RX. The IDLE interrupt ends a frame and copies it to a one-frame mailbox. TIM2 is a 1 MHz µs counter and DWT counts cycles. The console is USART3 on the probe's VCP (/dev/ttyACM0 here). The on-board probe runs J-Link OB firmware, which gives no 8 MHz MCO, so the clock runs from HSI (±1 % at 25 °C).

## Conventions

- Code passes `-Wall -Wextra -Wpedantic -Werror -Wshadow -Wstrict-prototypes -Wmissing-prototypes`. Interrupt handlers need a prototype.
- Format with `.clang-format` (Google-based, 4-space indent, 100 columns).
- Use the `pod_`/`crc32_`/`bsp_` prefix of the owning module. Results are `pod_result_t`.
