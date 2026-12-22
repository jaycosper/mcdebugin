# Field Firmware Update

How a McDebugin unit in the field updates both of its firmwares from a microSD card: the console's STM32 firmware and the pod's FPGA image. The pod side (updater image, link commands, build outputs) is implemented and simulated; the console side (package reader, self-update, pod update sequence) is specified here for the console firmware.

```
 microSD                 console (STM32F429)                       pod (Trion T20F169)
 ───────                 ───────────────────                       ───────────────────
 MCDEBUG.UPD ──read──▶  1. check the package
                         2. update itself (other flash bank, CRC,
                            swap banks, reset)
                         3. GET_STATUS: pod version differs?
                         4. FW_ENTER_UPDATER ─────── link ───────▶ application reloads the updater
                         5. FW_INFO / FW_ERASE / FW_WRITE ───────▶ updater rewrites the app slot
                         6. FW_CRC, FW_COMMIT ────────────────────▶ updater checks, writes the record
                         7. FW_BOOT, GET_STATUS ──────────────────▶ FPGA reloads the new application
```

Command encodings: `protocol/pod-commands.md` §9a. Constants: `protocol/pod_link.h` (`POD_CMD_FW_*`, `POD_FW_*`).

## 1. Hardware

No hardware change is needed. The design relies on:

- **Pod configuration flash** W25Q16JV (2 MB), x1 active SPI: `SS_N` (L1), `CCK` (K1), `CDI0` (J1) → flash DI, flash DO → `CDI1` (J2). The FPGA loads from it at power-up; the updater image also drives these pins as user I/O to erase and program the flash.
- **`CDI1` is shared** with `/WR` (`tgt_c[4]`) on the FPGA side of the bus translator. The updater keeps all translators off (OE_n high, and the board's 10 kΩ OE_n pull-ups hold them off while the FPGA loads), so the flash has the line to itself. Before the application reloads into the updater it also turns the translators off and stops driving every target pin (`top_efx`, during `reconfig_ctl`'s 16 µs delay).
- **Trion internal reconfiguration** (Efinix AN 010, "remote update"): the running design selects an image (`CBSEL`) and pulses `CONFIG`; the FPGA reloads from that image's flash address. Golden image at address 0, application image at `0x100000`. No external `CBSEL` pins are involved.
- **Console:** microSD (SDIO) for the package; STM32F429 with 2 MB flash in two banks for its own A/B update; the MCU-controlled pod power switch (TPS2553, `console/docs/hw-spec.md` §1.8), which is the pod's recovery reset.

The MAX 10 builds (`BOARD=pod`, dev kit) have no field update: `FW_ENTER_UPDATER` answers `NOT_IMPL`.

## 2. Pod flash map and boot policy

| Address | Size | Content | Written by |
|---------|------|---------|------------|
| `0x000000` | ≤ 1 MB | **Updater** (golden image, `top_golden`), 678,650 bytes for the T20 | Factory only (programmer) |
| `0x100000` | `0xFF000` (1020 KB) | **Application slot** (`top_efx`), 678,650 bytes for the T20 | Updater: `FW_ERASE`, `FW_WRITE` |
| `0x1FF000` | 4 KB | **Commit record**: magic `"PODI"`, length, CRC, ~CRC (16 bytes, LSB-first words) | Updater: `FW_COMMIT` |

The image CRC is CRC-32/MPEG-2 over the image bytes in flash order, each byte MSB first (`pod_fw_crc()` in `pod_link.h`).

At every power-up, and whenever the FPGA reloads image 0, the **updater**:

1. reads the flash JEDEC ID and the commit record;
2. if the record is valid (magic, CRC vs. ~CRC, length within the slot), CRCs the slot over the recorded length (0.17 s for a T20 image) and compares;
3. answers commands from then on; a command that arrived during the checks is held by the link layer and handled now, before the boot decision (its response is up to 0.17 s late);
4. **boot window:** 100 ms after the checks, if the CRC matched and no `FW_*` command has arrived, **boots the application** (reload with image 1). The updater therefore always answers for at least 100 ms after every start, also after the FPGA fell back from a rejected image, which lets the console tell "rejected" from "no pod".

`GET_STATUS` and `ECHO` do not stop the boot: the console can poll the pod during start-up. Any `FW_*` command does (`FW_ENTER_UPDATER` is the one to use). Every `FW_ERASE` / `FW_WRITE` erases the commit record first, so a partly written slot is never booted; only `FW_COMMIT`, after checking the CRC of what is in the slot, writes a new record.

The **application** never writes the flash. `FW_ENTER_UPDATER` makes it reload image 0 (the updater).

LED in the updater: on during the start-up checks, slow blink while an automatic boot is still pending, fast blink once the console has kept the pod in the updater.

## 3. Build and release outputs (pod)

From `pod/fw/efinix/` with `EFINITY_HOME` set:

```sh
./run.sh                      # application  -> outflow/pod_t20.hex
./run.sh --design golden      # updater      -> outflow/pod_t20_golden.hex
./make_flash_image.py         # -> outflow/pod_t20_flash.hex, pod_t20_app.bin, pod_t20_app.json
```

(`--board t20dk` on all three for the T20 development kit.)

`make_flash_image.py` merges the two bitstreams with Efinity's image merger in "Remote Update Flash Image" mode (`multi_image_merger.py -m selectable_flash_image -t internal`, golden at 0, application at `0x100000`). The merger writes the image address table and the remote-update enable into the header of **every** image (5 bytes of the application's header differ from `pod_t20.hex`), so the field image is cut from the merged file. The merger prints "Unexpected error: … NoneType" from its log-file setup; that is harmless. Outputs:

| File | Use |
|------|-----|
| `pod_t20_flash.hex` | Factory image of the whole flash (Efinity hex, one byte per line): updater, application and its commit record. Programmed once at bring-up with the Efinity Programmer. |
| `pod_t20_app.bin` | Field image: exactly the bytes for the application slot. Goes into the update package. |
| `pod_t20_app.json` | Its manifest: `length`, `crc32_mpeg2`, `fw_version`, `git_id` (as `GET_STATUS` w1), `slot_base`, `pod_type`. |

A release must use the updater that is in the field: the slot address in every image's header comes from the merge, and the field never gets a new updater. Keep the updater (golden) build and its slot layout fixed; rebuild only the application.

## 4. Update package (microSD)

One file in the card's root directory, `MCDEBUG.UPD`, all integers little-endian:

| Offset | Size | Field |
|--------|------|-------|
| 0 | 8 | Magic `"MCDUPD01"` |
| 8 | 4 | Package format version: 1 |
| 12 | 4 | Number of entries n |
| 16 | 32 × n | Entry table (below) |
| … | | Entry payloads, each at its offset |
| end − 4 | 4 | CRC-32/MPEG-2 (byte-wise, as above) of everything before it |

Entry (32 bytes):

| Offset | Size | Field |
|--------|------|-------|
| 0 | 4 | Type: 1 = console firmware (STM32 binary, linked for the bank it is written to), 2 = pod application image for pod type `target` |
| 4 | 4 | Target: type 1: board id (0 = current console); type 2: pod type (1 = Z80, as `GET_STATUS` w0 [7:0]) |
| 8 | 4 | Version: major << 16 \| minor << 8 \| patch |
| 12 | 4 | Git id (`GET_STATUS` w1 layout: hash << 4 \| dirty) |
| 16 | 4 | Payload offset from the start of the file |
| 20 | 4 | Payload length in bytes |
| 24 | 4 | Payload CRC-32/MPEG-2 (for type 2: equals `crc32_mpeg2` of the manifest and the `FW_COMMIT` w1) |
| 28 | 4 | Reserved, 0 |

A packaging script takes the console binary and `pod_t20_app.bin` + `pod_t20_app.json` and writes the file; it belongs with the console build (the console agent owns the format's reader and writer; this section is the agreed layout). Later CPUs' pods add type-2 entries with their own pod type.

## 5. Console sequence

### 5.1 Package check and console self-update

1. On request (menu, or a package found at boot), read `MCDEBUG.UPD`: check magic, format version, the file CRC and every entry's CRC. Reject the whole package on any error; nothing has been changed yet.
2. If the console entry's version or git id differs from the running firmware: program it into the **inactive** flash bank (STM32F429 dual-bank mode, 1 MB per bank), verify its CRC from flash, then switch banks (option byte `BFB2`) and reset. The old firmware stays in the other bank; if the new one does not start (watchdog during its first boot), switch back.
3. The new console firmware then continues with the pod step (5.2) from the same package. Updating the console first means the pod update always runs with the console firmware that was released with that pod image.

### 5.2 Pod update

The `FW_*` commands and the updater's behaviour are frozen: the updater in the field can never be changed, so every future console firmware must drive this sequence exactly as below. Pod time-outs: `pod-commands.md` §3.

1. **Need an update?** `GET_STATUS`. If w2 [7:4] = 0 (application) and w0 (version) and w1 (git id) equal the package entry's, the pod is current: done. `FW_ENTER_UPDATER` → `NOT_IMPL` means a MAX 10 pod: not updatable, done.
2. **Enter the updater.** Send `FW_ENTER_UPDATER` (from the application or the updater, both answer). Then repeat every 20 ms, each with a ~5 ms time-out (the link is silent while the FPGA reloads), until a response arrives; then `GET_STATUS` must show w2 [7:4] = 1 (updater) and mode 3. Give up after 3 s and go to recovery (5.3).
3. **Check the flash.** `FW_INFO`: w0 = `0xEF4015`, w1 = `0x100000`, w2 ≥ the image length. Otherwise stop: wrong pod hardware or updater.
4. **Erase** `[0x100000, 0x100000 + length)` rounded up to 4 KB: `FW_ERASE` 64 KB blocks while a whole aligned block fits, then 4 KB sectors (time-outs 2.5 s and 0.5 s; a T20 image needs ten 64 KB blocks and 6 sectors). The first erase also erases the commit record. `ERR_FLASH` 2: retry once, then stop and report.
5. **Write** the image in 128-byte chunks at 128-byte boundaries: `FW_WRITE` w0 = `0x100000` + offset, w1 = 128 (the last chunk shorter), data. Skip chunks that are all `0xFF` (already erased). Time-out ~10 ms; a lost response can be resent as is.
6. **Verify.** `FW_CRC` w0 = `0x100000`, w1 = length (time-out 1 s): must equal the entry CRC. On a mismatch, go back to step 4 (once), then stop and report.
7. **Commit.** `FW_COMMIT` w0 = length, w1 = CRC (time-out 1.5 s). From here on the pod boots the new image at every power-up.
8. **Boot.** `FW_BOOT` w0 = 1. Then poll `GET_STATUS` every 20 ms with a ~5 ms time-out (at least 5 polls land in the updater's 100 ms window after a fallback). Success: w2 [7:4] = 0 and w0/w1 equal the package entry. If the updater answers instead (w2 [7:4] = 1), the FPGA rejected the image (its own bitstream check) and fell back; report the failure. Allow up to 45 s: a rejected image is retried 6 times before the fallback (AN 010).

At 10 Mbit/s a 128-byte `FW_WRITE` is ~0.15 ms on the wire plus ~0.4 ms programming, so a T20 image (5,302 chunks) takes ~3–4 s to write, plus ~1.5 s of erase (typical; up to ~20 s worst case) and 0.2 s of CRC. Show progress: erase, write (percent), verify, boot.

### 5.3 Recovery

| Situation | What the console sees | Recovery |
|-----------|-----------------------|----------|
| Power or cable lost during erase / write / commit | Pod comes back in the updater (no valid record), stays there | Run 5.2 from step 2 |
| New application has a bug and never answers | No response after power-up | Switch pod power off ≥ 0.5 s and on (TPS2553), then step 2: the `FW_ENTER_UPDATER` stream catches the updater during its checks or its 100 ms window. Reinstall the same or an older package |
| FPGA rejects the image (bad bitstream with a good CRC, e.g. a T13 image on a T20) | After `FW_BOOT`, the updater answers again after up to ~41 s; at every power-up the pod then retries the image for up to ~41 s before the updater window | Step 2 during the window, then reinstall a correct image |
| Console update failed | Console runs the old bank | Re-run from 5.1 |
| Updater (golden) corrupted | Nothing answers, ever | Not possible in the field (never written); factory reprogramming |

## 6. Pod firmware implementation

| Module | Role |
|--------|------|
| `modules/spi_flash` | x1 SPI NOR master (mode 0, `sys_clk`/4 = 31.25 MHz): JEDEC ID, read, page program, 4 KB / 64 KB erase, with write enable and status polling (3 s limit) |
| `modules/reconfig_ctl` | Reconfiguration trigger: waits 16 µs (response on the wire, pins settled), sets `CBSEL` and `ENA`, raises `CONFIG` |
| `modules/fw_updater` | Updater command handler and boot policy (§2) |
| `modules/pod_golden` | Updater core: `pod_protocol` + `fw_updater` + `spi_flash` + `reconfig_ctl`, LED |
| `efinix/src/top_golden.sv` | Updater top: PLL clock, link, flash pins, reconfiguration block, translators off |
| `modules/pod_cmd` | `FW_ENTER_UPDATER` (parameter `pHAS_UPDATER`, set in `top_efx`); `FW_INFO`…`FW_BOOT` → `WRONG_MODE` |
| `efinix/src/top_efx.sv` | `reconfig_ctl` (image 0) and the target release before the reload |

Interface Designer (`make_peri.py`): both designs enable the internal reconfiguration block on `sys_clk` (`set_device_property("RU", …)`: `o_rc_cbsel`, `o_rc_ena`, `o_rc_config`, `i_rc_error`). `--design golden` builds the updater's design: same oscillator, PLL and link pins, the four flash pins as user I/O, the translator controls and LED on the application's balls, no target pins.

Tests: `sim-pod_golden` (host UART + W25Q16JV model: blank flash, parameter errors, a full update, `FW_BOOT`, automatic boot, `FW_ENTER_UPDATER` in the window, `GET_STATUS` not stopping the boot, an erased and a corrupted image, a flash time-out); `sim-pod_core` test 24 (application side).

## 7. Open points

- **Checked on hardware** (T20 kit, 2026-12-21, logic analyser on the flash pins):
  - **Power-up boot:** the updater loads in 0.505 s (x1, DIV8 ≈ 10.9 MHz), reads the commit record and CRCs the application in 174 ms, waits the 100 ms window, then reloads with image 1 (`0x100000`). The application has CDONE 1.284 s after CRESET.
  - **Bitstream options:** this needs `oscillator_clock_divider` DIV8 set explicitly (unset, the configuration clock ran at ~83 MHz and the load failed) and `spi_low_power_mode` off (on, the flash is in deep power-down when the updater reads it); `efinix/make_project.py`, `efinix/README.md`.
  - **Still to check on hardware:** `FW_ENTER_UPDATER` (reload with `CBSEL` = 0; the merger's report lists `2'b00` → `0x000000`, `2'b01` → `0x100000`), `FW_BOOT`, and `ERROR` after a fallback.
- The application cannot tell the console why it reloaded; the updater cannot tell a power-up from a fallback (`ERROR` is 1 in both). Neither is needed by the sequence above.
- Signed packages (authenticity), if ever required, belong in the console's package check; the pod trusts the console.
