# Pod Command Set (v0.5)

Complete encoding of every handheld → pod command and its response, for the handheld (STM32) firmware. It covers the commands in `docs/requirements.md` §7 and RUN (emulation) mode. Message framing, line timing and link-level error handling are in `protocol/pod-link-protocol.md`. Constants are mirrored in `protocol/pod_link.h` (C, handheld) and `pod/fw/inc/protocol_pkg.sv` (pod).

All commands below are implemented in the pod firmware (`pod/fw/modules/pod_cmd` and the modules it drives) and tested end to end by `sim-pod_core`. The pod reports firmware 0.4.0 in `GET_STATUS`. v0.5 adds the field firmware update (§9a, `0x50`–`0x57`; whole flow in `pod/docs/fw-update.md`): `FW_ENTER_UPDATER` in the application, the other `FW_*` commands in the updater (the golden image), `GET_STATUS` w2 [7:4] (which image runs), mode 3 (UPDATE) and `ERR_FLASH` (8). These are tested by `sim-pod_core` (application side) and `sim-pod_golden` (updater). v0.4 adds RUN mode: `SET_MODE` RUN with its options and errors, `GET_RUN_STATUS` (`0x40`) and `GET_CPU_REGS` (`0x41`) (§4a; design in `pod/docs/emulation.md`). Codes `0x42`–`0x4F` (trace, breakpoints) are reserved and answer `ERR_UNKNOWN_CMD`. v0.3 changed `GET_PINS` (activity words w3–w5).

## 1. Packets

Every packet, in both directions, is a sequence of 32-bit words: **header, payload (0–64 words), CRC**. Each word is sent **least-significant byte first**, so a `uint32_t` array on the STM32 goes out by DMA as is.

**Header word**

| Bits | Field | Command (handheld → pod) | Response (pod → handheld) |
|------|-------|--------------------------|---------------------------|
| 31:24 | marker | `0xA5` | `0xA5` |
| 23:16 | payload length | Command payload words (exact, see each command) | Response payload words |
| 15:8 | tag | Any; pick a new one per command | Copied from the command |
| 7:0 | code | Command code | Command code on success; command code `\| 0x80` on error |

**CRC word:** CRC-32/MPEG-2 (poly `0x04C11DB7`, init `0xFFFFFFFF`, no reflection, no final XOR) over the header and payload words, each word fed MSB first. This is the STM32F4 CRC unit: reset, write each word to `CRC->DR`, read `CRC->DR`.

**Example packets** (words, then bytes on the wire). Use them as test vectors:

| Packet | Words | Bytes on the wire |
|--------|-------|-------------------|
| `GET_STATUS`, tag 01 | `A5000101 FD4BAC4E` | `01 01 00 A5 4E AC 4B FD` |
| `READ` mem `0x0100`, 4 bytes, tag 02 | `A5020210 00000100 00000004 FB4ED14D` | `10 02 02 A5 00 01 00 00 04 00 00 00 4D D1 4E FB` |
| its response: BS 0, bytes `31 ED 00 C3` | `A5020210 00000000 C300ED31 CA0FE43D` | `10 02 02 A5 00 00 00 00 31 ED 00 C3 3D E4 0F CA` |
| `READ` of 0 bytes, tag 03 → error response `BAD_PARAM`, detail 1 | `A5010390 00000103 4DA09E32` | `90 03 01 A5 03 01 00 00 32 9E A0 4D` |
| `SET_IDLE` kick: `0xA5` to mem `0x4000` every 1000 µs, tag 04 | `A5030405 00A50001 00004000 000003E8 70E1B2D9` | `05 04 03 A5 01 00 A5 00 00 40 00 00 E8 03 00 00 D9 B2 E1 70` |
| `PIN_SHORT_TEST`, tag 05 | `A5000530 689CFDC0` | `30 05 00 A5 C0 FD 9C 68` |

In the tables below, **w0, w1, …** are payload words (word 1 of the packet is w0); header and CRC are not repeated.

## 2. Conventions

- **One response per command**, sent when the command has finished (all its bus cycles done), with the command's tag. One command outstanding at a time (`pod-link-protocol.md` §4).
- **Error response:** code = command `| 0x80`, payload 1 word:

  | Bits | Field |
  |------|-------|
  | 7:0 | Error code (table below) |
  | 15:8 | Detail: for `BAD_PARAM`, the index of the offending payload word; otherwise 0 |
  | 31:16 | 0 |

- **Check order:** code known → payload length → mode → test running (`BUSY`) → target power (`PIN_SHORT_TEST`) → parameters. The first failing check is reported; nothing is executed.
- **Lengths are exact**, except `WRITE` (2 + ⌈n/4⌉) and `ECHO` (any). A wrong length → `BAD_LENGTH`.
- **Byte arrays** (memory data) are packed 4 per word in address order, first byte in bits `[7:0]`; the last word is zero-padded. A byte buffer on the STM32 can be sent and received as is.
- **Reserved** bits: send 0. The pod ignores them, except where a command says otherwise (`SET_IDLE` bit 9, `SIG_CONFIG` w2).
- **Times** are in pod ticks (`sys_clk`, 125 MHz = 8 ns) unless a field says µs; `GET_CLOCK` w6 gives the tick rate.
- **Settings** (`SET_*`, `SIG_CONFIG`) take effect immediately and last until changed or the pod resets. Their defaults are listed with each command.
- **Retries:** a lost response looks like a time-out, and a resent command runs again. The *Retry* column of §3 marks which commands are safe to resend blindly. For the others, read state first (`GET_TEST_STATUS`, `READ`) before resending.

### Error codes

| Code | Name | Meaning |
|------|------|---------|
| 1 | `ERR_UNKNOWN_CMD` | Code not assigned (or reserved for emulation) |
| 2 | `ERR_BAD_LENGTH` | Payload length wrong for this command |
| 3 | `ERR_BAD_PARAM` | Field out of range; detail = payload word index |
| 4 | `ERR_WRONG_MODE` | Not allowed in the current mode (bus commands, tests and the pin test need TEST) |
| 5 | `ERR_BUSY` | A background test or loop is running; stop it first (`STOP_TEST`) |
| 6 | `ERR_NOT_IMPL` | Valid request not supported by this firmware (`FW_ENTER_UPDATER` on the MAX 10 builds) |
| 7 | `ERR_NO_POWER` | Target supply not good (`PIN_SHORT_TEST`, before or during the test; `SET_MODE` RUN) |
| 8 | `ERR_FLASH` | Updater only (§9a). Detail 1: CRC mismatch (`FW_COMMIT`); 2: flash time-out (erase or program did not finish in 3 s); 3: no valid application image (`FW_BOOT`) |

### Common fields

**Bus address word (BA)**, used by `READ`, `WRITE`, `FILL`, `READ_LOOP`, `WRITE_LOOP`:

| Bits | Field |
|------|-------|
| 15:0 | Start address |
| 17:16 | Space: 0 = memory, 1 = I/O, 2 = M1 (opcode fetch + refresh; read only). 3 → `BAD_PARAM` 0 |
| 19:18 | Reserved |
| 20 | FIXED: don't increment the address (e.g. an I/O FIFO port) |
| 31:21 | Reserved |

Addresses wrap from `0xFFFF` to `0x0000`. I/O cycles put the full 16-bit address on the bus.

**Bus status word (BS)**, w0 of every `READ`/`WRITE`/`FILL` response (and `GET_TEST_STATUS` w7), accumulated over all the command's cycles:

| Bits | Field |
|------|-------|
| 0 | WAIT_TIMEOUT: a cycle was cut short by the wait limit (`SET_BUS`) |
| 1 | CLK_LOST: the target clock was lost during a cycle |
| 2 | INTERNAL: at least one cycle ran on the internal clock |
| 15:3 | 0 |
| 31:16 | Total wait states inserted (saturating) |

**Pin word layout** (`GET_PINS`, `PIN_SHORT_TEST`); a bit is the line level, 1 = high:

| Bits | Lines |
|------|-------|
| 15:0 | A15–A0 (bit n = An) |
| 23:16 | D7–D0 (bit 16 + n = Dn) |
| 31:24 | CPU outputs: bit 24 `/M1`, 25 `/MREQ`, 26 `/IORQ`, 27 `/RD`, 28 `/WR`, 29 `/RFSH`, 30 `/HALT`, 31 `/BUSACK` |

## 3. Command summary

Modes: T = TEST, S = STOP, R = RUN, U = the updater (§9a; mode 3). The updater answers only `GET_STATUS`, `GET_MODE`, `ECHO` and the `FW_*` commands; anything else → `WRONG_MODE`. *Busy*: what happens while a background test runs. *Time* is the pod's processing time, excluding the link; size the handheld time-out from it plus ~50 µs.

| Code | Name | Cmd words | Rsp words | Modes | While busy | Retry | Time |
|------|------|-----------|-----------|-------|------------|-------|------|
| `0x01` | `GET_STATUS` | 0 | 4 | all | OK | safe | µs |
| `0x02` | `GET_MODE` | 0 | 1 | all | OK | safe | µs |
| `0x03` | `SET_MODE` | 1 | 1 | all | `BUSY` | safe | µs |
| `0x04` | `GET_IDLE` | 0 | 4 | all | OK | safe | µs |
| `0x05` | `SET_IDLE` | 3 | 0 | all | OK | safe¹ | µs |
| `0x06` | `GET_PINS` | 0 | 6 | all | OK | safe⁶ | µs |
| `0x08` | `GET_CLOCK` | 0 | 7 | all | OK | safe | µs |
| `0x09` | `GET_CLOCK_CFG` | 0 | 3 | all | OK | safe | µs |
| `0x0A` | `SET_CLOCK_CFG` | 3 | 0 | all | OK | safe² | µs |
| `0x0B` | `GET_BUS` | 0 | 1 | all | OK | safe | µs |
| `0x0C` | `SET_BUS` | 1 | 0 | all | OK | safe | µs |
| `0x10` | `READ` | 2 | 1 + ⌈n/4⌉ | T | `BUSY` | safe³ | ≤ ~0.6 ms |
| `0x11` | `WRITE` | 2 + ⌈n/4⌉ | 1 | T | `BUSY` | safe³ | ≤ ~0.6 ms |
| `0x12` | `FILL` | 3 | 1 | T | `BUSY` | safe³ | ≤ 65536 cycles |
| `0x20` | `RAM_TEST` | 5 | 0 | T | `BUSY` | no⁴ | µs (starts) |
| `0x21` | `ROM_CRC` | 3 | 0 | T | `BUSY` | no⁴ | µs (starts) |
| `0x22` | `READ_LOOP` | 3 | 0 | T | `BUSY` | no⁴ | µs (starts) |
| `0x23` | `WRITE_LOOP` | 4 | 0 | T | `BUSY` | no⁴ | µs (starts) |
| `0x28` | `GET_TEST_STATUS` | 0 | 8 | all | OK | safe | µs |
| `0x29` | `STOP_TEST` | 0 | 8 | all | OK | safe | ≤ 2 bus cycles |
| `0x2A` | `GET_TEST_ERRORS` | 0 | 0–32 | all | OK | safe | µs |
| `0x30` | `PIN_SHORT_TEST` | 0 | 4 | T | `BUSY` | safe | ~35 µs |
| `0x38` | `SIG_CONFIG` | 3 | 0 | all | OK | no⁵ | µs |
| `0x39` | `GET_SIGNATURE` | 0 | 4 | all | OK | safe | µs |
| `0x40` | `GET_RUN_STATUS` | 0 | 8 | all | OK | safe | µs |
| `0x41` | `GET_CPU_REGS` | 0 | 7 | all | OK | safe | µs |
| `0x50` | `FW_ENTER_UPDATER` | 0 | 0 | T, U | `BUSY` | safe | µs, then reload ~1 s⁷ |
| `0x51` | `FW_INFO` | 0 | 6 | U | – | safe | µs |
| `0x52` | `FW_ERASE` | 2 | 0 | U | – | safe | 4 KB ≤ 0.4 s, 64 KB ≤ 2 s |
| `0x53` | `FW_WRITE` | 2 + ⌈n/4⌉ | 0 | U | – | safe⁸ | ≤ 3 ms |
| `0x54` | `FW_READ` | 2 | ⌈n/4⌉ | U | – | safe | µs |
| `0x55` | `FW_CRC` | 2 | 1 | U | – | safe | 256 ns per byte (0.54 s for 2 MB) |
| `0x56` | `FW_COMMIT` | 2 | 0 | U | – | safe | CRC time + ≤ 0.4 s |
| `0x57` | `FW_BOOT` | 1 | 0 | U | – | safe | µs, then reload ~1 s⁷ |
| `0x7F` | `ECHO` | 0–64 | same | all, U | OK | safe | µs |

1. Restarts the watchdog period timer and clears the kick counter.
2. With w0 bit 8 (clear counters) set, a repeat clears the counters again.
3. Repeats the same bus cycles. That is safe for memory, but not for I/O ports with side effects (FIFOs, latches, status registers that clear on read).
4. A repeated start while the test runs answers `BUSY` (harmless). If the first test has already finished, the repeat starts it again and its results are lost. Check `GET_TEST_STATUS` before resending.
5. Clears the signature results gathered so far.
6. A repeat reports levels correctly, but the activity of the lost response is gone: each read clears it.
7. After the response the FPGA reloads from flash: the link is silent until the new image runs (§9a).
8. Programming only clears bits, so rewriting the same data is harmless; different data needs an erase first.

A bus cycle takes 3–4 T-states plus waits: about 1 µs at 4 MHz, so a 128-byte `READ` is ~96 µs of bus time and a 65536-byte `FILL` ~50 ms at 4 MHz (200 ms at 1 MHz). Scale the time-out with the count.

## 4. Pod and mode

### `GET_STATUS` (0x01)

Command: no payload. Response, 4 words:

| Word | Bits | Field |
|------|------|-------|
| w0 | 7:0 | Pod type: 1 = Z80 |
| | 15:8 | Firmware version major |
| | 23:16 | Firmware version minor |
| | 31:24 | Firmware version patch |
| w1 | 3:0 | Build state: 0 = clean git tree, `0xF` = dirty |
| | 31:4 | Git short hash (7 hex digits) |
| w2 | 3:0 | Mode: 0 TEST, 1 RUN, 2 STOP; 3 UPDATE in the updater |
| | 7:4 | Image running: 0 = application, 1 = updater (golden image, §9a). The updater reports its own version and git id in w0/w1 and 0 in w2 [31:8] |
| | 8 | Target clock present |
| | 9 | Running on the internal clock |
| | 10 | Background test or loop running |
| | 11 | Target power good (≥ 4.5 V for 10 ms; drops below 4.25 V) |
| | 15:12 | 0 |
| | 31:16 | Target supply, mV (0 on the dev kit: not measured) |
| w3 | 7:0 | UART framing errors (wraps) |
| | 15:8 | Commands dropped: CRC error, bad header, truncated, or arrived while one was in progress (wraps) |
| | 23:16 | Responses not sent (oversize; wraps) |
| | 31:24 | 0 |

### `GET_MODE` (0x02), `SET_MODE` (0x03)

| | Word | Bits | Field |
|---|------|------|-------|
| `SET_MODE` command | w0 | 3:0 | Mode: 0 TEST (default), 1 RUN, 2 STOP |
| | | 7:4 | 0 |
| | | 8 | RUN: pull the target `/RESET` low for 100–101 ms first (resets the whole board; Trion pod only) |
| | | 9 | RUN: `OUT (C),0` writes `0xFF` (CMOS Z84C00) instead of `0x00` (NMOS) |
| | | 31:10 | 0 |
| `GET_MODE` / `SET_MODE` response | w0 | 3:0 | Mode now in effect (3 = UPDATE: the updater runs; not settable) |

- **TEST:** the pod runs bus cycles only for commands, tests and the idle behaviours.
- **STOP:** no bus activity at all; bus commands, tests and the pin test → `WRONG_MODE`.
- **RUN:** the pod is the board's Z80 (§4a). Bus commands, tests and the pin test → `WRONG_MODE`.
- Errors: modes above 2 or a nonzero reserved bit → `BAD_PARAM` 0; any change while a test runs → `BUSY`; RUN with target power not good → `NO_POWER`. A missing target clock is not an error: the CPU waits for it. RUN while already in RUN changes nothing (options included); to restart, go to TEST first.
- Bits 8–9 are used only when entering RUN; they are ignored for TEST and STOP.
- Leaving RUN (to TEST or STOP) takes effect at the end of the CPU's current machine cycle (§4a). Until then bus commands, tests and the pin test answer `BUSY`; retry after a few µs, or after up to the wait limit (`SET_BUS`) in target clocks when the board holds `/WAIT` low.

### `GET_IDLE` (0x04), `SET_IDLE` (0x05)

The idle behaviours in TEST mode (`docs/requirements.md` §3.1): bus cycles the pod runs on its own when nothing else is going on (no command in progress, no background test, no pin test, mode TEST).

`SET_IDLE` command, 3 words (response: no payload). `GET_IDLE` response, 4 words (w0–w2 as set, plus w3):

| Word | Bits | Field | Default |
|------|------|-------|---------|
| w0 | 0 | Watchdog kick enable | 0 |
| | 1 | DRAM refresh enable | 0 |
| | 9:8 | Watchdog space: 0 = memory, 1 = I/O (bit 9 set → `BAD_PARAM` 0) | 0 |
| | 23:16 | Watchdog value written | 0 |
| w1 | 15:0 | Watchdog address | 0 |
| | 31:16 | Refresh address (the M1 cycles' fetch address) | 0 |
| w2 | 31:0 | Watchdog period, µs (0 = no kicks) | 0 |
| w3 | 31:0 | `GET_IDLE` only: kicks issued since `SET_IDLE` (saturating) | |

- **Watchdog kick:** one write cycle of the value to the address, every period. The first kick comes one period after `SET_IDLE`. The timer always runs. A kick that falls due while the bus is in use goes out as soon as the bus is free, and kicks that pile up meanwhile merge into one.
  - **No kicks during a background test or loop.** A test that runs longer than the target's watchdog time-out lets the watchdog fire. It resets the target board (the pod ignores `/RESET` in TEST mode). Use a short test, or disable the board watchdog.
- **DRAM refresh:** back-to-back M1 cycles (opcode fetch at the refresh address, then refresh with `{I, R}`, R stepping), one every 5 T-states, as a halted Z80 would. They are ordinary memory reads at the refresh address, so point it at ROM. Commands interleave: a command waits for at most one refresh cycle.

### `GET_PINS` (0x06)

Command: no payload. Response, 6 words: the level of every line at the FPGA pins (w0–w2, 1 = high), and its **activity** (w3–w5, same bit layout, 1 = the line changed level).

Each line's state for display: **Toggling** if its activity bit is set, otherwise **High** or **Low** from its level bit. A toggling line's level bit still gives its level at the moment of the read.

**Activity:**
- **What counts:** a line is active if its level changed (in either direction, once or many times) since the previous `GET_PINS`. Only changes from about the last second count.
  - A line that was high, pulsed low and went high again before the read reports Toggling, not High.
  - A single change (high → low, then stays low) also reports Toggling, for one read.
- **Window:** changes are kept in two half-second banks. A change is reported for at least 0.5 s and at most 1 s after it happened, or only until the next `GET_PINS` if that comes sooner. Polled faster than every 0.5 s, every change is reported exactly once. After a gap of more than 1 s, a line that has been steady for the last second reads plainly High or Low.
- **What is detected:** lines are sampled every pod tick (8 ns) through a 2-flop synchronizer, so pulses longer than about 10 ns are always caught; shorter ones may be missed.
- **The pod's own activity counts too:** lines the pod drives itself also show activity (bus commands, background tests, idle behaviours, `PIN_SHORT_TEST`).

| Word | Bits | Field |
|------|------|-------|

| Word | Bits | Field |
|------|------|-------|
| w0 | 15:0 | A15–A0 |
| | 23:16 | D7–D0 |
| | 31:24 | 0 |
| w1 | 7:0 | Bits 0–7 = `/M1 /MREQ /IORQ /RD /WR /RFSH /HALT /BUSACK` |
| | 31:8 | 0 |
| w2 | 0 | `/WAIT` |
| | 1 | `/INT` |
| | 2 | `/NMI` |
| | 3 | `/RESET` |
| | 4 | `/BUSREQ` |
| | 5 | CLK (synchronized sample; for frequency use `GET_CLOCK`) |
| | 6 | Probe level from the handheld |
| | 31:7 | 0 |
| w3 | 23:0 | Activity of the w0 lines (A15–A0, D7–D0); 31:24 = 0 |
| w4 | 7:0 | Activity of the w1 lines; 31:8 = 0 |
| w5 | 6:0 | Activity of the w2 lines (CLK is always active while the target clock runs); 31:7 = 0 |

Address and CPU outputs are driven by the pod in TEST mode, so they read back the pod's own levels (the last cycle's address, controls inactive). The data bus and CPU inputs show the target. With target power off (`GET_STATUS` w2 bit 11 = 0) the translators are disabled and the values are undefined. To find stuck or shorted outputs, use `PIN_SHORT_TEST`.

## 4a. RUN mode (emulation)

In RUN the pod runs the board's own code at the target clock, T-state for T-state, with a Z80 core (T80) in the FPGA: the board works as if a Z80 were in the socket. Sequence on `SET_MODE` RUN:

1. Any bus cycle in progress finishes; the idle behaviours stop.
2. The clock source is forced to Target (the `SET_CLOCK_CFG` setting comes back on leaving RUN).
3. Option bit 8: the target `/RESET` is pulled low for 100–101 ms.
4. The CPU is held in reset until the target `/RESET` has been high for 3 target clocks, then starts at address 0. While the target `/RESET` is low (reset button, watchdog) the CPU is held in reset again, as a real one.
5. The CPU runs until the next `SET_MODE` TEST or STOP. It stops at the end of a machine cycle (bus quiet), so no cycle is cut short. If the board holds `/WAIT` low, or the clock stops, it is cut after the wait limit (`SET_BUS`; 65536 target clocks with no limit) or at once (no clock). The pins then go back to the TEST idle state. Counters and registers stay readable until the next RUN. A later RUN always starts from reset (no resume).

`/BUSREQ` is honoured: on a grant the pod stops driving A0–A15, `/MREQ`, `/IORQ`, `/RD`, `/WR` and D0–D7, then pulls `/BUSACK` low (Trion pod; the MAX 10 pod board can't release only those lines). `/INT`, `/NMI`, `/WAIT` work as on a Z80. `GET_STATUS`, `GET_CLOCK` and `GET_PINS` work as in the other modes; `GET_PINS` shows the running board.

### `GET_RUN_STATUS` (0x40)

Command: no payload. Any mode (after Stop it shows the last RUN). Counters start at 0 when RUN is entered. Response, 8 words:

| Word | Bits | Field |
|------|------|-------|
| w0 | 0 | Running |
| | 1 | CPU in reset (entering RUN, `/RESET` pulse, target `/RESET` low) |
| | 2 | Target `/RESET` low now |
| | 3 | Halted (`/HALT` low) |
| | 4 | Bus granted (`/BUSACK` low) |
| | 5 | Target `/WAIT` low now |
| | 6 | No target clock |
| | 7 | Stopped: a RUN ended; counters and registers are frozen |
| | 8 | The Stop cut a machine cycle short (`/WAIT` held low, or no clock) |
| | 9 | Target `/RESET` pulse in progress (option bit 8) |
| | 15:10 | 0 |
| | 31:16 | Target `/RESET`s seen while running (wraps); a count that keeps rising means a reset loop (watchdog) |
| w1 | 15:0 | Address of the last opcode fetch (`/M1` with `/MREQ`); 31:16 0 |
| w2 | 31:0 | Opcode fetches, prefix bytes included (wraps) |
| w3 | 31:0 | Bus cycles: memory, I/O and interrupt acknowledge, without refresh (wraps) |
| w4 | 15:0 | Interrupt acknowledges (`/M1` with `/IORQ`; wraps) |
| | 31:16 | `/NMI` falling edges while running (wraps) |
| w5 | 31:0 | Wait states requested by the board (`/WAIT` low at T2/Tw; wraps) |
| w6 | 15:0 | Target clock losses while in RUN (wraps) |
| | 31:16 | Target clock glitches while in RUN (wraps) |
| w7 | 31:0 | Time in RUN, ms (including reset) |

A running board shows the fetch counter moving and w1 changing; a stuck one shows w1 frozen, halted, endless waits (w5 rising fast) or resets.

### `GET_CPU_REGS` (0x41)

Command: no payload. Any mode. Snapshot of the CPU registers, taken at every opcode fetch (prefix bytes included, so the snapshot can be mid-instruction after `CB`/`DD`/`ED`/`FD`) and at Stop. Layout for pod type 1 (Z80), 7 words; 16-bit pairs as H:L (`AF` = A in 15:8, F in 7:0):

| Word | Bits | Field |
|------|------|-------|
| w0 | 15:0 / 31:16 | `AF` / `AF'` |
| w1 | 15:0 / 31:16 | `BC` / `BC'` |
| w2 | 15:0 / 31:16 | `DE` / `DE'` |
| w3 | 15:0 / 31:16 | `HL` / `HL'` |
| w4 | 15:0 / 31:16 | `IX` / `IY` |
| w5 | 15:0 / 31:16 | `SP` / `PC` |
| w6 | 7:0 | `I` |
| | 15:8 | `R` |
| | 17:16 | Interrupt mode |
| | 18 | IFF1 |
| | 19 | IFF2 |
| | 23:20 | 0 |
| | 24 | Valid: a snapshot was taken in the current or last RUN |
| | 25 | Taken at Stop |
| | 31:26 | 0 |

Taken at an opcode fetch, `PC` is the fetch address (w1 of `GET_RUN_STATUS`) and the other registers hold the results of the instructions before it.

## 5. Clock (`pod/docs/clocking.md`)

### `GET_CLOCK` (0x08)

Command: no payload. Response, 7 words. Times are in pod ticks; window = 16 target periods.

| Word | Bits | Field |
|------|------|-------|
| w0 | 0 | Target clock present |
| | 1 | Measurement valid (a full window since the last loss) |
| | 2 | Running on the internal clock |
| | 7:3 | 0 |
| | 15:8 | Clock loss count (saturating) |
| | 31:16 | Glitch count (saturating) |
| w1 | 23:0 | Period, window average |
| w2 | 23:0 | High time, window average |
| w3 | 23:0 | Low time, window average |
| w4 | 23:0 | Shortest period in the window |
| w5 | 23:0 | Longest period in the window |
| w6 | 31:0 | Pod tick frequency, Hz (125 000 000) |

Frequency = w6 / w1. Variation = w5 − w4.

### `GET_CLOCK_CFG` (0x09), `SET_CLOCK_CFG` (0x0A)

`SET_CLOCK_CFG` command, 3 words (response: no payload). `GET_CLOCK_CFG` response, the same 3 words:

| Word | Bits | Field | Default |
|------|------|-------|---------|
| w0 | 1:0 | Source: 0 = AUTO (target clock, internal while it is lost), 1 = TARGET only, 2 = INTERNAL only; 3 → `BAD_PARAM` 0 | 0 |
| | 8 | `SET` only: clear the loss and glitch counters (reads back 0) | |
| w1 | 31:0 | Internal clock NCO step: f = f_tick × step / 2³³, step = round(f × 2³³ / f_tick) (`pod_nco_step()`); 0 = stopped; capped at 12.5 MHz | `0x10624DD3` (4 MHz) |
| w2 | 23:0 | Loss time-out, ticks (0 = never) | 1250 (10 µs) |

### `GET_BUS` (0x0B), `SET_BUS` (0x0C)

`SET_BUS` command, 1 word (response: no payload). `GET_BUS` response, the same word:

| Word | Bits | Field | Default |
|------|------|-------|---------|
| w0 | 15:0 | Wait limit: wait states before a cycle is cut short and WAIT_TIMEOUT set; 0 = no limit | 1024 |
| | 23:16 | I register (refresh address high byte) | 0 |

## 6. Bus access (TEST mode)

Bytes run back to back as Z80 machine cycles, with no idle T-states between them.

### `READ` (0x10)

| | Word | Bits | Field |
|---|------|------|-------|
| Command | w0 | | BA (memory, I/O or M1) |
| | w1 | 15:0 | Byte count n, 1–128 (else `BAD_PARAM` 1) |
| Response | w0 | | BS |
| | w1… | | n bytes packed, ⌈n/4⌉ words |

### `WRITE` (0x11)

| | Word | Bits | Field |
|---|------|------|-------|
| Command | w0 | | BA (memory or I/O; M1 → `BAD_PARAM` 0) |
| | w1 | 15:0 | Byte count n, 1–128 (else `BAD_PARAM` 1) |
| | w2… | | n bytes packed, ⌈n/4⌉ words. The payload length must be exactly 2 + ⌈n/4⌉ (else `BAD_LENGTH`) |
| Response | w0 | | BS |

### `FILL` (0x12)

| | Word | Bits | Field |
|---|------|------|-------|
| Command | w0 | | BA (memory or I/O) |
| | w1 | 16:0 | Count, 1–65536 (else `BAD_PARAM` 1) |
| | w2 | 7:0 | Value |
| Response | w0 | | BS |

## 7. Tests and loops (start, then poll)

One test or loop runs at a time, in the background. The start command answers at once with no payload. Then poll `GET_TEST_STATUS`; end with `STOP_TEST` or wait for done. While one runs, bus commands, other starts, `SET_MODE` and `PIN_SHORT_TEST` → `BUSY`. Status and settings commands stay available.

### `RAM_TEST` (0x20)

| Word | Bits | Field |
|------|------|-------|
| w0 | 15:0 | Start address |
| w1 | 15:0 | End address, inclusive, ≥ start (else `BAD_PARAM` 1) |
| w2 | 0 | Walking 0s |
| | 1 | Walking 1s |
| | 2 | Random data (needs w4) |
| | 8 | Stop on the first error |
| | | At least one of bits 0–2 (else `BAD_PARAM` 2) |
| w3 | 15:0 | Passes (0 = until stopped) |
| w4 | 31:0 | Random seed |

Each pass runs the enabled sub-tests in order:
- **Walking 0s / walking 1s:** per address, for each bit b, write `~(1<<b)` / `1<<b` and read it back. Finds stuck and shorted data bits.
- **Random:** write the whole range from a xorshift32 sequence (low byte of each step), then regenerate it and read the range back. Finds address-line faults (aliasing). The seed is w4 + pass index (seed 0 is used as 1), so passes differ.

Every mismatch is an error `{actual, expected, address}`. With stop on error, no new cycles are issued after the first error; the cycles in flight (at most 2) still complete and are checked.

### `ROM_CRC` (0x21)

| Word | Bits | Field |
|------|------|-------|
| w0 | 15:0 | Start address |
| w1 | 15:0 | End address, inclusive, ≥ start (else `BAD_PARAM` 1) |
| w2 | 15:0 | Passes (0 = until stopped) |

The CRC is CRC-32/MPEG-2 over the bytes in address order: the link CRC, fed bytewise (CRC unit in 8-bit mode, or software). A pass whose CRC differs from pass 1 sets CRC_CHANGED.

### `READ_LOOP` (0x22)

| Word | Bits | Field |
|------|------|-------|
| w0 | | BA (memory, I/O or M1; FIXED repeats one address) |
| w1 | 16:0 | Bytes per pass, 1–65536 (else `BAD_PARAM` 1) |
| w2 | 15:0 | Passes (0 = until stopped) |

The bytes read are CRC'd per pass as in `ROM_CRC`, so an unstable input shows up as CRC_CHANGED.

### `WRITE_LOOP` (0x23)

| Word | Bits | Field |
|------|------|-------|
| w0 | | BA (memory or I/O; M1 → `BAD_PARAM` 0) |
| w1 | 16:0 | Bytes per pass, 1–65536 (else `BAD_PARAM` 1) |
| w2 | 15:0 | Passes (0 = until stopped) |
| w3 | 7:0 | Value |
| | 8 | Alternate: value on even passes (the first is pass 0), ~value on odd passes |

### `GET_TEST_STATUS` (0x28), `STOP_TEST` (0x29)

Command: no payload. Response, 8 words. `STOP_TEST` stops issuing cycles, waits for the ones in flight, then reports; with nothing running it just reports. The last test's status stays readable until the next test starts.

| Word | Bits | Field |
|------|------|-------|
| w0 | 3:0 | Test: 0 none, 1 RAM, 2 ROM CRC, 3 read loop, 4 write loop |
| | 4 | Running |
| | 5 | Done: all requested passes completed (0 after a stop or stop-on-error) |
| | 6 | Stopped on error |
| | 7 | CRC_CHANGED |
| | 31:8 | 0 |
| w1 | 31:0 | Passes completed |
| w2 | 31:0 | Error count (saturating) |
| w3 | | First error: `[15:0]` address, `[23:16]` expected, `[31:24]` actual |
| w4 | | Last error, same layout |
| w5 | 31:0 | CRC of the last complete pass (ROM CRC, read loop) |
| w6 | 31:0 | CRC of the first pass |
| w7 | | BS accumulated over the test |

### `GET_TEST_ERRORS` (0x2A)

Command: no payload. Response: 0–32 words, the first errors of the current or last test in order, each `[15:0]` address, `[23:16]` expected, `[31:24]` actual. The payload length is the number of errors logged.

## 8. Pin short test

### `PIN_SHORT_TEST` (0x30)

Command: no payload. Needs TEST mode, no test running, and target power good (else `ERR_NO_POWER`; also when power drops during the test). Takes ~35 µs. Response, 4 words, in the pin word layout (§2):

| Word | Bits | Field |
|------|------|-------|
| w0 | 31:0 | Lines read **low** in a pattern that drove them high |
| w1 | 31:0 | Lines read **high** in a pattern that drove them low |
| w2 | 7:0 | Number of failing patterns (0 = all lines good) |
| | 15:8 | Index k of the first failing pattern |
| | 31:16 | 0 |
| w3 | 31:0 | Lines as read in pattern k (0 if none failed) |

How it works: the pod tests the 32 lines it drives (A, D, CPU outputs) through the translators. For each pattern it drives the lines for 0.5 µs, then turns the translators around and reads the target side about 70 ns later, while the lines float on their own capacitance. A good line still holds the driven level. A line stuck to a rail, or pulled by a short to another line, does not.

Patterns, in order; the CPU outputs stay inactive (high) except in the last eight:

| k | A/D lines (bits 23:0) | CPU outputs (bits 31:24) |
|---|-----------------------|--------------------------|
| 0–23 | Walking 1: only bit k high | All high |
| 24–47 | Walking 0: only bit k − 24 low | All high |
| 48–55 | All low | Walking 0: only output k − 48 low |

Reading the result:

| Result | Likely fault |
|--------|--------------|
| Line in w0 only, ~24 failing patterns | Line stuck low / shorted to GND |
| Line in w1 only, ~24 failing patterns | Line stuck high / shorted to +5 V |
| Two lines in w0 (or w1), ~4 failing patterns | The two lines shorted together. Pattern k drove one of them; w3 shows the other one disturbed |

Expected value of pattern k for comparing with w3: the table above.

Caveats:
- Lines with strong pull-ups or pull-downs (below ~2 kΩ) can drift during the float time and be flagged. Compare against a known-good board of the same type.
- The pin test is safe for the board when it is in normal working order:
  - While A/D are walked, the controls stay inactive, so no memory or I/O cycle takes place.
  - Each control line is pulsed low alone for 0.5 µs, with A/D = 0. A board that decodes an I/O port from `/IORQ` and the address alone, without `/RD` or `/WR`, may see an access to port 0.
  - Shorted lines are driven against each other for at most 0.5 µs per pattern.

## 9. Signature analysis (`docs/requirements.md` §8.1)

The pod samples the probe level once per bus cycle of the running background test or loop (the stimulus) and shifts the samples into a 16-bit LFSR. The window gates which samples count, giving one signature per window. Configure with `SIG_CONFIG`, start any test or loop, then read `GET_SIGNATURE`. Idle-behaviour and command cycles are never sampled.

### `SIG_CONFIG` (0x38)

Command, 3 words (response: no payload). Any mode. Clears all signature results.

| Word | Bits | Field | Default |
|------|------|-------|---------|
| w0 | 0 | Enable | 0 |
| | 1 | Address-qualified window (else one window per pass) | 0 |
| w1 | 15:0 | Start address (address-qualified) | 0 |
| | 31:16 | Stop address (address-qualified) | 0 |
| w2 | 3:0 | Sample delay, ticks, 0–15 (probe cable delay compensation) | 0 |
| | 31:4 | Must be 0 (else `BAD_PARAM` 2) | |

**Sample point:** in each cycle the pod samples where the Z80 latches data: the T3 rising edge for M1 cycles, the T3 falling edge for all others. It then takes the sample after the delay plus a fixed pipeline of about 3 ticks (synchronizer and registers): about 24–144 ns after the edge as seen by the pod.

**LFSR** (HP 5004A, x¹⁶ + x¹² + x⁹ + x⁷ + 1), starting at 0 for each window:

```c
fb = sample ^ (q >> 6 & 1) ^ (q >> 8 & 1) ^ (q >> 11 & 1) ^ (q >> 15 & 1);
q  = (uint16_t)(q << 1 | fb);
```

**Window:**
- **Per pass (default):** a window opens with the first cycle of the test (when configured mid-test: at the next pass boundary), and closes and reopens at every pass boundary. A pass cut short by `STOP_TEST` is discarded.
- **Address-qualified:** opens at a stimulus cycle whose address is the start address (that sample is the first); closes after the stimulus cycle at the stop address (that sample is the last). Start = stop gives one-sample windows.

**Stimulus choice:** use `ROM_CRC`, `READ_LOOP` or `WRITE_LOOP` with a fixed value, or `RAM_TEST` walking 0s/1s. These repeat exactly every pass. Two stimuli change from pass to pass and so always show as unstable:
- `RAM_TEST` random data (the seed changes per pass);
- `WRITE_LOOP` with alternate set.

### `GET_SIGNATURE` (0x39)

Command: no payload. Response, 4 words:

| Word | Bits | Field |
|------|------|-------|
| w0 | 15:0 | Signature of the last completed window |
| | 16 | Valid: at least one window completed |
| | 17 | Stable: the last two windows matched |
| | 18 | Changed: some window differed from the first (sticky; node unstable) |
| | 19 | Overrun: a sample point came while the previous sample was still pending (should not occur) |
| | 20 | Enabled |
| | 21 | A window is open |
| | 31:22 | 0 |
| w1 | 31:0 | Samples (bus cycles) in the last window |
| w2 | 31:0 | Windows completed (saturating) |
| w3 | 15:0 | Signature of the first window |
| | 31:16 | 0 |

**Display:** the handheld shows the 16-bit value as 4 characters, `sig[15:12]` first, each nibble mapped through `0123456789ACFHPU`. Signatures learned and compared on the pod (learn/compare mode) are consistent by construction. Whether they match the printed signatures of a real HP 5004A setup (bit order, start/stop edge conventions) is not yet verified (§11).

## 9a. Firmware update (`pod/docs/fw-update.md`)

The Trion pod's configuration flash (W25Q16JV, 2 MB; the T20 kit has a W25Q32JV, same map) holds two FPGA images: the **updater** (golden image) at address 0, which loads at every power-up, and the **application** in a slot at `0x100000`. The updater checks the application and boots it ~0.27 s after it starts unless the console keeps it (`FW_ENTER_UPDATER`). The application never writes the flash; the updater cannot change itself. So an interrupted update always leaves a working updater, and the console can retry.

| Address | Size | Content |
|---------|------|---------|
| `0x000000` | ≤ 1 MB | Updater (golden image; 678,650 bytes for a T20). Not writable over the link |
| `0x100000` | 1020 KB (`0xFF000`) | Application slot: `FW_ERASE` / `FW_WRITE` only here |
| `0x1FF000` | 4 KB | Commit record (written by `FW_COMMIT` only): bytes 0–3 magic `"PODI"` (`0x49444F50` as a little-endian word), 4–7 image length, 8–11 image CRC, 12–15 ~CRC, each word LSB first |

**Image CRC** (`FW_CRC`, `FW_COMMIT`, the record): CRC-32/MPEG-2 over the bytes in flash order, each byte MSB first. This is the link CRC with the image bytes packed big-endian into words, i.e. on the STM32 CRC unit feed `__REV()` of each little-endian word; a tail of 1–3 bytes needs a software step (or compute the whole CRC in software).

**Boot policy (updater, at every power-up or reload):** read the JEDEC ID and the record; if the record is valid (magic, ~CRC, length in the slot), CRC the slot over the recorded length (0.17 s for 678,650 bytes; under 1 ms without a valid record). Commands are answered from then on. Then the **boot window**: 100 ms after the checks, if the CRC matched and no `FW_*` command has arrived, reload with the application. So the updater always answers for at least 100 ms after each start, including after the FPGA fell back from a rejected image. A command that arrives during the checks is held and handled when they end, before the boot decision (its response comes late: up to 0.17 s). `GET_STATUS` and `ECHO` do not stop the boot. Any `FW_ERASE` / `FW_WRITE` first erases the record, so a slot that is being rewritten is never booted.

**Errors common to the updater:** any command other than `GET_STATUS`, `GET_MODE`, `ECHO` and `FW_*` → `WRONG_MODE`. In the application, `FW_INFO` … `FW_BOOT` → `WRONG_MODE`.

### `FW_ENTER_UPDATER` (0x50)

Command: no payload. Response: no payload.

- **Application** (TEST mode, nothing running): answers, then releases the target (translators off), and ~16 µs later reloads the FPGA from the updater image. The link is silent while the FPGA reloads (5.4 Mbit over x1 SPI: roughly 0.1–0.6 s depending on the configuration clock; to be measured on the board) and while the updater checks the application (≤ 0.17 s). In RUN or STOP → `WRONG_MODE`; a test running or leaving RUN → `BUSY`; MAX 10 builds → `NOT_IMPL`.
- **Updater:** answers; no automatic boot from then on until the next power-up or reload.
- To get into the updater reliably, send `FW_ENTER_UPDATER` every ~20 ms (each with a short time-out, ~5 ms) until `GET_STATUS` w2 [7:4] = 1 (updater). This also works from power-up, which is the recovery path when the application does not answer: cycle the pod power and repeat `FW_ENTER_UPDATER` (`pod/docs/fw-update.md` §4).

### `FW_INFO` (0x51)

Command: no payload. Response, 6 words:

| Word | Bits | Field |
|------|------|-------|
| w0 | 23:0 | Flash JEDEC ID (manufacturer, type, capacity), read at start-up: `0xEF4015` for the pod's W25Q16JV, `0xEF4016` for the T20 kit's W25Q32JV. Any SPI NOR with standard commands and 3-byte addresses and ≥ 2 MB (capacity code ≥ `0x15`) works: the slot and record addresses are fixed (w1, w2) |
| w1 | 31:0 | Application slot base: `0x100000` |
| w2 | 31:0 | Slot size in bytes: `0xFF000` |
| w3 | 0 | Commit record valid |
| | 1 | Application image OK: the record is valid and the slot's CRC matched it (power-up check or `FW_COMMIT`). Required by `FW_BOOT` |
| | 2 | The FPGA's reconfiguration error flag (Efinix `ERROR`; 1 after power-up and after a failed reload) |
| | 3 | Commit record sector blank |
| | 31:4 | 0 |
| w4 | 31:0 | Recorded image length (0 if the record is not valid) |
| w5 | 31:0 | Recorded image CRC (0 if the record is not valid) |

### `FW_ERASE` (0x52)

| Word | Field |
|------|-------|
| w0 | Flash address, a multiple of the size |
| w1 | Size: `0x1000` (4 KB sector) or `0x10000` (64 KB block); else `BAD_PARAM` 1 |

The whole range must lie inside the application slot (`0x100000` ≤ w0, w0 + w1 ≤ `0x1FF000`), else `BAD_PARAM` 0. The 64 KB block at `0x1F0000` overlaps the record: erase that range in 4 KB sectors. Erases the commit record first if it is not blank. Response when done; a flash that stays busy for 3 s → `ERR_FLASH` 2.

### `FW_WRITE` (0x53)

| Word | Field |
|------|-------|
| w0 | Flash address |
| w1 | Byte count n, 1–128; else `BAD_PARAM` 1 |
| w2… | Data, ⌈n/4⌉ words, bytes packed as in §2 |

Length must be 2 + ⌈n/4⌉ (`BAD_LENGTH`). w0 … w0 + n − 1 must be inside the slot and inside one 256-byte flash page (`(w0 & 0xFF) + n ≤ 256`), else `BAD_PARAM` 0; 128-byte chunks at 128-byte boundaries always qualify. Programs the bytes (page program; erase first). Erases the commit record first if it is not blank. Response when programmed (typ. 0.4 ms, ≤ 3 ms); time-out → `ERR_FLASH` 2.

### `FW_READ` (0x54)

| Word | Field |
|------|-------|
| w0 | Flash address, anywhere in the 2 MB (the updater can be read too) |
| w1 | Byte count n, 1–128; else `BAD_PARAM` 1. w0 + n > `0x200000` → `BAD_PARAM` 0 |

Response: ⌈n/4⌉ words, the bytes packed as in §2.

### `FW_CRC` (0x55)

| Word | Field |
|------|-------|
| w0 | Flash address |
| w1 | Byte count, 1 – `0x200000`; else `BAD_PARAM` 1. w0 + w1 > `0x200000` → `BAD_PARAM` 0 |

Response, 1 word: the image CRC (above) of those bytes. The flash is read at 31.25 MHz: 256 ns per byte, 0.17 s for the 678,650-byte T20 image.

### `FW_COMMIT` (0x56)

| Word | Field |
|------|-------|
| w0 | Image length in bytes, 1 – `0xFF000`; else `BAD_PARAM` 0 |
| w1 | Expected image CRC |

CRCs the slot from `0x100000` over w0 bytes. A mismatch → `ERR_FLASH` 1 (nothing written; the record stays erased). A match erases and writes the commit record; then `FW_INFO` w3 bits 0–1 are set and the updater boots this image at power-up. Time-out → `ERR_FLASH` 2.

### `FW_BOOT` (0x57)

| Word | Field |
|------|-------|
| w0 | Image: 1 (the application). Else `BAD_PARAM` 0 |

Needs an image that passed its CRC check (`FW_INFO` w3 bit 1), else `ERR_FLASH` 3. Answers, then ~16 µs later restarts the pod through the board supervisor (`/MR`, a full CRESET): the updater starts again (answering ~0.9 s after the command) and boots the application, which answers ~1.5 s after the command. Updater answers in the first 3 s are therefore normal. Without a supervisor on `/MR` (T20 kit) it reloads the FPGA from the application slot ~11 ms after the response (`pod/docs/fw-update.md` 5.2 step 8, 5.4). Check with `GET_STATUS` (w2 [7:4] = 0 and the new version in w0/w1). If the application image is valid by CRC but the FPGA rejects it, the FPGA retries 6 times and falls back to the updater (up to ~41 s, Efinix AN 010); the updater then runs again, with its boot window.

## 10. Bring-up

### `ECHO` (0x7F)

Command: 0–64 words, anything. Response: the same words. Works in every mode, also while a test runs, and in the updater.

## 11. Open

- Emulation: trace buffer (`GET_TRACE`, `0x42`, phase 2) and breakpoints (`0x43`–`0x4F`).
- Watchdog kicks during long background tests (§4 `SET_IDLE`): currently none.
- Check signature bit order and display against a real HP 5004A / service-manual signature (manual-compatible mode).
- Whether `FILL` should become a background operation if long fills hit handheld time-out limits.
