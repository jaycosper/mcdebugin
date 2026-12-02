# Pod Command Set (v0.1)

Encoding of the handheld → pod commands listed in `requirements.md` §7. Message framing, header, CRC and link error handling are in `docs/pod-link-protocol.md`. Constants are mirrored in `fw/common/pod_link.h` (C, handheld) and `fw/generic-pod/inc/protocol_pkg.sv` (pod).

Status column: **v0.1** = implemented (`fw/generic-pod/modules/pod_cmd`, `pod_test`; tested end to end by `sim-pod_core`); **later** = encoding fixed now, implemented with its feature; **TBD** = code reserved, layout open.

## 1. Conventions

- **Codes:** a command's header `cmd_rsp` is its code, `0x01`–`0x7F`.
- **Responses:** every command gets exactly one response, sent when the command has finished (all its bus cycles done), with the command's `tag`.
  - Success: `cmd_rsp` = the command code; payload as listed below.
  - Failure: `cmd_rsp` = command code `| 0x80`; payload is one word, `[7:0]` error code, `[15:8]` detail (index of the offending payload word for `BAD_PARAM`), `[31:16]` 0.
- **Words** are 32-bit, sent LSB byte first. **Byte arrays** (memory data) are packed 4 per word in address order, first byte in bits `[7:0]`; the last word is padded with zeros. So a byte buffer on the STM32 can be sent/received as is.
- **Lengths are exact:** a command with a payload length other than listed is rejected with `BAD_LENGTH` (for READ/WRITE the length follows from the byte count).
- **Reserved** bits and fields are sent as 0 and ignored on receipt.
- **Time units:** pod times are in pod clock ticks (`sys_clk`, 125 MHz = 8 ns). `GET_CLOCK` returns the tick frequency, so the handheld need not hard-code it.
- **Settings** (`SET_*`) take effect immediately, persist until changed or pod reset, and each has a matching `GET_*` returning the same layout.

### Error codes

| Code | Name | Meaning |
|------|------|---------|
| 1 | `ERR_UNKNOWN_CMD` | Code not assigned |
| 2 | `ERR_BAD_LENGTH` | Payload length wrong for this command |
| 3 | `ERR_BAD_PARAM` | Field out of range; detail = payload word index |
| 4 | `ERR_WRONG_MODE` | Not allowed in the current pod mode (e.g. bus access in RUN) |
| 5 | `ERR_BUSY` | A test/loop is running; stop it first (`STOP_TEST`) |
| 6 | `ERR_NOT_IMPL` | Assigned but not implemented in this pod firmware |

### Common fields

**Bus address word (BA)**, used by READ, WRITE, FILL and the loops:

| Bits | Field |
|------|-------|
| 15:0 | Start address |
| 17:16 | Space: 0 = memory, 1 = I/O, 2 = M1 (opcode fetch, read only) |
| 20 | FIXED: don't increment the address (e.g. read an I/O FIFO port) |
| 31:21 | Reserved |

Addresses wrap from `0xFFFF` to `0x0000`. I/O cycles put the full 16-bit address on the bus.

**Bus status word (BS)**, first word of every response that ran bus cycles, accumulated over all its cycles:

| Bits | Field |
|------|-------|
| 0 | WAIT_TIMEOUT: a cycle was cut short by the wait limit (`SET_BUS`) |
| 1 | CLK_LOST: the target clock was lost during the command |
| 2 | INTERNAL: at least one cycle ran on the internal clock |
| 15:3 | Reserved |
| 31:16 | Total wait states inserted (saturating) |

## 2. Command summary

| Code | Name | Cmd words | Rsp words | Status |
|------|------|-----------|-----------|--------|
| `0x01` | `GET_STATUS` | 0 | 4 | v0.1 |
| `0x02` | `GET_MODE` | 0 | 1 | v0.1 |
| `0x03` | `SET_MODE` | 1 | 1 | v0.1 (TEST/STOP), RUN later |
| `0x04` | `GET_IDLE` | 0 | 3 | later |
| `0x05` | `SET_IDLE` | 3 | 0 | later |
| `0x06` | `GET_PINS` | 0 | 3 | later (needs pin I/O) |
| `0x08` | `GET_CLOCK` | 0 | 7 | v0.1 |
| `0x09` | `GET_CLOCK_CFG` | 0 | 3 | v0.1 |
| `0x0A` | `SET_CLOCK_CFG` | 3 | 0 | v0.1 |
| `0x0B` | `GET_BUS` | 0 | 1 | v0.1 |
| `0x0C` | `SET_BUS` | 1 | 0 | v0.1 |
| `0x10` | `READ` | 2 | 1 + ⌈n/4⌉ | v0.1 |
| `0x11` | `WRITE` | 2 + ⌈n/4⌉ | 1 | v0.1 |
| `0x12` | `FILL` | 3 | 1 | v0.1 |
| `0x20` | `RAM_TEST` | 5 | 0 | v0.1 |
| `0x21` | `ROM_CRC` | 3 | 0 | v0.1 |
| `0x22` | `READ_LOOP` | 3 | 0 | v0.1 |
| `0x23` | `WRITE_LOOP` | 4 | 0 | v0.1 |
| `0x28` | `GET_TEST_STATUS` | 0 | 8 | v0.1 |
| `0x29` | `STOP_TEST` | 0 | 8 | v0.1 |
| `0x2A` | `GET_TEST_ERRORS` | 0 | 0–32 | v0.1 |
| `0x30` | `PIN_SHORT_TEST` | - | - | TBD |
| `0x38` | `SIG_CONFIG` | 3 | 0 | later |
| `0x39` | `GET_SIGNATURE` | 0 | 3 | later |
| `0x40`–`0x4F` | Emulation / breakpoints | - | - | TBD |
| `0x7F` | `ECHO` | 0–64 | same | v0.1 |

## 3. Pod and mode

**`GET_STATUS` (0x01)** → 4 words:

| Word | Bits | Field |
|------|------|-------|
| 0 | 7:0 | Pod type: 1 = Z80 |
| | 15:8, 23:16, 31:24 | Firmware version major, minor, patch |
| 1 | 31:4, 3:0 | Git short hash (28 bits); state 0 = clean build, 0xF = dirty |
| 2 | 3:0 | Mode (below) |
| | 8 | Target clock present |
| | 9 | Running on the internal clock |
| | 10 | Test/loop running |
| | 11 | Target power present (0 until measured) |
| | 31:16 | Target supply in mV (0 = not measured) |
| 3 | 7:0, 15:8, 23:16 | Link counters: receive errors, dropped commands, dropped responses (saturating) |

**Modes:** 0 = TEST (default: bus idle between commands, bus commands allowed), 1 = RUN (emulation, later), 2 = STOP (no bus activity, idle behaviours off; bus commands → `ERR_WRONG_MODE`).

**`GET_MODE` (0x02)** → w0 `[3:0]` mode. **`SET_MODE` (0x03)**: w0 `[3:0]` mode → w0 mode now in effect. Changing mode while a test runs → `ERR_BUSY`.

**`GET_IDLE` (0x04) / `SET_IDLE` (0x05)**: idle behaviours in TEST mode (`requirements.md` §3.1).

| Word | Bits | Field |
|------|------|-------|
| 0 | 0 | Watchdog kick enable |
| | 1 | DRAM refresh enable (continuous refresh cycles while idle) |
| | 9:8 | Watchdog space: 0 = memory, 1 = I/O |
| | 23:16 | Watchdog value written |
| 1 | 15:0 | Watchdog address |
| 2 | 31:0 | Watchdog period, µs (0 = disabled) |

**`GET_PINS` (0x06)** → 3 words, levels as seen at the pins (1 = high):

| Word | Bits | Field |
|------|------|-------|
| 0 | 15:0, 23:16 | Address bus, data bus |
| 1 | 0..7 | `/M1 /MREQ /IORQ /RD /WR /RFSH /HALT /BUSACK` |
| 2 | 0..6 | `/WAIT /INT /NMI /RESET /BUSREQ` CLK, probe |

## 4. Clock (`docs/clocking.md`)

**`GET_CLOCK` (0x08)** → 7 words. Times are in pod ticks; window = 16 target periods.

| Word | Bits | Field |
|------|------|-------|
| 0 | 0 | Target clock present |
| | 1 | Measurement valid (a full window since the last loss) |
| | 2 | Running on the internal clock |
| | 15:8 | Clock loss count (saturating) |
| | 31:16 | Glitch count (saturating) |
| 1 | 23:0 | Period, window average |
| 2 | 23:0 | High time, window average |
| 3 | 23:0 | Low time, window average |
| 4 | 23:0 | Shortest period in the window |
| 5 | 23:0 | Longest period in the window |
| 6 | 31:0 | Pod tick frequency, Hz (125 000 000) |

Frequency = w6 / w1. Variation = w5 − w4.

**`GET_CLOCK_CFG` (0x09) / `SET_CLOCK_CFG` (0x0A)**:

| Word | Bits | Field |
|------|------|-------|
| 0 | 1:0 | Source: 0 = AUTO (default), 1 = TARGET, 2 = INTERNAL |
| | 8 | (SET only) clear the loss and glitch counters |
| 1 | 31:0 | Internal clock NCO step: f_internal = f_tick × step / 2³³, so step = round(f × 2³³ / f_tick). 0 = stopped. Capped at 12.5 MHz |
| 2 | 23:0 | Loss time-out in ticks (default 1250 = 10 µs; 0 = never) |

Default internal clock: 4 MHz (step `0x10624DD3`).

**`GET_BUS` (0x0B) / `SET_BUS` (0x0C)**: w0 `[15:0]` wait limit (wait states before a cycle is cut short and `WAIT_TIMEOUT` set; 0 = no limit; default 1024), `[23:16]` I register (refresh address high byte; default 0).

## 5. Bus access (TEST mode)

**`READ` (0x10)**: w0 BA, w1 `[15:0]` byte count n, 1–128. → w0 BS, then n bytes packed (⌈n/4⌉ words). Space M1 runs opcode-fetch cycles (with refresh).

**`WRITE` (0x11)**: w0 BA, w1 `[15:0]` n, 1–128, then n bytes packed. → w0 BS. Space M1 → `ERR_BAD_PARAM` (detail 0).

**`FILL` (0x12)**: w0 BA (memory or I/O), w1 count, 1–65536, w2 `[7:0]` value. → w0 BS. Runs up to 65536 write cycles: about 200 ms at 1 MHz, so scale the handheld time-out with the count.

Bytes run back to back as Z80 machine cycles with no idle T-states. A 128-byte read at 4 MHz takes ~96 µs of bus time.

## 6. Tests and loops (start, then poll)

One test or loop runs at a time, in the background. The start command responds immediately (empty payload); poll with `GET_TEST_STATUS`, end with `STOP_TEST` or wait for done. Other bus commands while one runs → `ERR_BUSY`; `GET_STATUS`, `GET_CLOCK`, `GET_PINS`, `GET_TEST_*`, `STOP_TEST` stay available. (Requirements §7 had single-pass tests answer directly; start/poll is used for all, so no response ever waits on a long test.)

**`RAM_TEST` (0x20)**: w0 `[15:0]` start, w1 `[15:0]` end (inclusive, ≥ start, else `BAD_PARAM` 1), w2 flags: bit0 walking 0s, bit1 walking 1s, bit2 random data (seed w4), bit8 stop on first error (at least one of bits 0–2, else `BAD_PARAM` 2); w3 `[15:0]` passes (0 = until stopped); w4 random seed.

Each pass runs the enabled sub-tests in order:
- **Walking 0s / walking 1s:** per address, for each of the 8 bits, write the pattern (`~(1<<b)` / `1<<b`) and read it back. Finds stuck and shorted data bits.
- **Random:** write the whole range from a xorshift32 sequence (low byte of each step), then regenerate the sequence and read the range back. Finds address-line faults (aliasing), which per-address tests miss. The seed is w4 + pass index, so passes differ (seed 0 is used as 1).

Every mismatch counts as an error `{actual, expected, address}`. With stop on error, no new cycles are issued after the first error; the cycles already in flight (at most 2) still complete and are checked.

**`ROM_CRC` (0x21)**: w0 start, w1 end (inclusive, ≥ start), w2 `[15:0]` passes (0 = until stopped). CRC-32/MPEG-2 over the bytes in address order (same CRC as the link, fed bytewise). A pass whose CRC differs from pass 1 sets CRC_CHANGED.

**`READ_LOOP` (0x22)**: w0 BA (memory, I/O or M1; FIXED repeats one address), w1 bytes per pass, 1–65536, w2 `[15:0]` passes (0 = until stopped). The bytes read are CRC'd per pass like `ROM_CRC`, so an unstable input shows up as CRC_CHANGED.

**`WRITE_LOOP` (0x23)**: as `READ_LOOP` (memory or I/O), plus w3 `[7:0]` value, bit8 alternate: value on even passes (first pass = 0), ~value on odd passes.

**`GET_TEST_STATUS` (0x28)**, **`STOP_TEST` (0x29)** → 8 words. `STOP_TEST` stops issuing cycles, waits for the ones in flight, then reports; with nothing running it just reports. The status of the last test stays readable until the next test starts. Done = all requested passes completed (0 after a stop or stop-on-error).

| Word | Bits | Field |
|------|------|-------|
| 0 | 3:0 | Test: 0 none, 1 RAM, 2 ROM CRC, 3 read loop, 4 write loop |
| | 4, 5, 6, 7 | Running, done, stopped on error, CRC_CHANGED |
| 1 | 31:0 | Passes completed |
| 2 | 31:0 | Error count (saturating) |
| 3 | | First error: `[15:0]` address, `[23:16]` expected, `[31:24]` actual |
| 4 | | Last error, same layout |
| 5 | 31:0 | CRC of the last complete pass (ROM CRC, read loop) |
| 6 | 31:0 | CRC of the first pass |
| 7 | | BS accumulated over the test |

**`GET_TEST_ERRORS` (0x2A)** → up to 32 words, the first errors in order, each in the error layout above.

## 7. Signature analysis (`requirements.md` §8.1)

**`SIG_CONFIG` (0x38)**: w0 bit0 enable (signatures gathered during the next loop/test), bit1 address-qualified start/stop; w1 `[15:0]` start address, `[31:16]` stop address; w2 `[7:0]` sample point in ticks after the qualifying clock edge (cable delay compensation).

**`GET_SIGNATURE` (0x39)** → w0 `[15:0]` signature (raw LFSR, HP 5004A polynomial), bit16 valid, bit17 stable over all passes; w1 cycles sampled per pass; w2 passes. The handheld formats the 4-character HP form.

## 8. Bring-up

**`ECHO` (0x7F)**: payload 0–64 words → the same payload back. Works in every mode.

## 9. Open

- Pin numbering for `GET_PINS` is fixed above; `PIN_SHORT_TEST` layout waits for the pin driver design.
- Emulation control and breakpoints (`0x40`–`0x4F`).
- Whether FILL should become a background operation if long fills hit handheld time-out limits.
