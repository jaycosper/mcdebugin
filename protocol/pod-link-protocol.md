# Handheld ↔ Pod Link Protocol

Brief spec of the serial link between the handheld (STM32F429, master) and the pod (MAX 10 FPGA, slave), for implementing the handheld side. Requirements background: `docs/requirements.md` §6 (link) and §7 (command set). Pod implementation: `pod/fw/modules/{uart_phy,msg_decoder,msg_encoder,pod_protocol}` and `pod/fw/inc/protocol_pkg.sv`. Those sources are authoritative if this note disagrees.

Status: the physical and message layers are implemented and simulated on the pod. Command codes and the full command / response layouts are in **`protocol/pod-commands.md`** (v0.3, all implemented; example packets with CRCs in its §1). C constants and helpers: `protocol/pod_link.h`.

## 1. Physical layer

| Item | Value |
|------|-------|
| Signalling | UART, **8N1, LSB first, 10 Mbit/s**, line idles high |
| Wiring | 2 LVDS pairs, full duplex: handheld TX → pod RX, pod TX → handheld RX. External LVDS driver/receiver ICs on the handheld (part TBD); FPGA native LVDS on the pod |
| Handheld USART | USART1 or USART6 (APB2), `OVER8 = 1`. Exactly 10 Mbit/s needs PCLK2 = 90 MHz (SYSCLK 180 MHz). At SYSCLK 168 MHz the nearest rates are 10.5 / 9.33 Mbit/s |
| Rate tolerance | The pod receiver re-syncs on every start bit and is simulated with the peer at +2 % baud. Stay within ±2 % |
| Idle / unplugged | The handheld RX should fail-safe to idle high (receiver with fail-safe bias, or a pull) |

## 2. Message format

A message is a sequence of 32-bit words: **header, then `payload_length` payload words, then a CRC word**. Each word goes on the wire **least-significant byte first**, so a `uint32_t` array in STM32 memory can be sent and received with DMA as-is.

```
 word 0      header
 word 1..N   payload (N = payload_length, 0..64)
 word N+1    CRC-32
```

### Header word

| Bits | Field | Value |
|------|-------|-------|
| 31:24 | `marker` | `0xA5`, always |
| 23:16 | `payload_length` | Payload length in **32-bit words**, 0..64 (`pMAX_PAYLOAD_DW` = 64, 256 bytes) |
| 15:8 | `tag` | Chosen by the handheld; the response carries the command's tag (see §5) |
| 7:0 | `cmd_rsp` | Command code (handheld → pod) or response code (pod → handheld); see `protocol/pod-commands.md` |

Wire order of the header is therefore: `cmd_rsp`, `tag`, `payload_length`, `0xA5`.

```c
#define POD_MARKER 0xA5u
#define POD_MAX_PAYLOAD_WORDS 64u
static inline uint32_t pod_hdr(uint8_t cmd, uint8_t tag, uint8_t len_words) {
    return ((uint32_t)POD_MARKER << 24) | ((uint32_t)len_words << 16) |
           ((uint32_t)tag << 8) | cmd;
}
```

### CRC

CRC-32/MPEG-2 over the header word and every payload word, in message order:

- polynomial `0x04C11DB7`, init `0xFFFFFFFF`, no input/output reflection, no final XOR
- each word is processed as a 32-bit value, MSB first (independent of the LSB-first wire order)

This is exactly what the **STM32F4 hardware CRC unit** computes: reset it (`CRC->CR = CRC_CR_RESET`), write each `uint32_t` word to `CRC->DR`, then read `CRC->DR`. The CRC word itself is sent LSB byte first like any other word.

**Test vectors** (computed with the pod's reference algorithm; verify the STM32 CRC unit against these first):

| Words | CRC | Bytes on the wire (whole message) |
|-------|-----|-----------------------------------|
| `A5000001` | `2F526D92` | `01 00 00 A5 92 6D 52 2F` |
| `A5020701 12345678 DEADBEEF` | `22589D85` | `01 07 02 A5 78 56 34 12 EF BE AD DE 85 9D 58 22` |

## 3. Framing

- **Message end** is given by the header length. **Line idle** is the resync mechanism: the pod treats ≥ **40 idle bit times (4 µs at 10 Mbit/s)** as a message boundary.
- **Send each message without internal pauses of 40 bit times or more.** A DMA transfer of the whole message guarantees this. A gap that long aborts the partial message on the pod.
- The pod sends each response with no gaps inside it, then the line goes idle. On the handheld, receive with **USART idle-line detection** (`IDLEIE`) plus RX DMA. Treat an idle event as "message complete", then validate it (marker, length vs bytes received, CRC).
- Back-to-back messages with no gap are legal on the pod's receiver. With the poll-only model (§4) this doesn't normally occur.

## 4. Transaction model

- **Poll-only, strict request/response:** the handheld sends one command and the pod sends exactly one response. The pod never sends unsolicited messages. **One command outstanding at a time.**
- **Time-out and retry are the handheld's job.** The pod gives no NAK for link errors; it silently drops:
  - a command with a CRC mismatch (counted on the pod)
  - a header with a bad marker or `payload_length` > 64: bytes are discarded until the line goes idle
  - a command that arrives while the previous one is still being processed: it is skipped by its length and counted
  - a message cut short by a line idle
- Suggested handheld policy: time out after a few ms for simple commands, then resend with a **new tag**. Commands that take long (tests, loops) are to be designed as "start, then poll status" (`docs/requirements.md` §7) so no single response is slow.
- Because a lost *response* also looks like a time-out, a retried command may execute twice on the pod. Keep commands idempotent where practical; the command-set design should note any that are not.

## 5. Responses

- Header `marker` = `0xA5`, `tag` = the command's tag, `cmd_rsp` = the command code, or command code | 0x80 for an error response (`protocol/pod-commands.md` §1), `payload_length` = response payload words, then payload and CRC as above.
- The handheld should check: marker, `payload_length` ≤ 64 and consistent with the bytes received, CRC, and that the tag matches the outstanding command. Discard anything else and let the time-out retry.

## 6. Timing figures

| Item | Value |
|------|-------|
| One byte on the wire | 1 µs |
| Smallest message (header + CRC) | 8 bytes, 0.8 µs |
| Largest message (64-word payload) | 264 bytes, 26.4 µs |
| 128-byte `READ` response (BS + 32 data words) | 140 bytes, 14 µs |
| Pod idle detect after the last byte | 4 µs |

## 7. Current pod firmware (bring-up target)

The pod runs the v0.3 command set (`protocol/pod-commands.md`). Use **`ECHO` (0x7F)** for link bring-up: it returns the command's payload (0..64 words) unchanged with the same tag, so a correct handheld implementation gets back exactly the bytes it sent. Other codes are answered as specified, including error responses.

On the EK-10M08E144 dev kit there is no target connector: the target clock input is tied low, so the pod runs on its internal clock (AUTO falls back to it), `READ` returns `0xFF` bytes and `WRITE`/`FILL` complete normally. Target power is not measured (`GET_STATUS` w2: 0 mV, power bit 0), so `PIN_SHORT_TEST` answers `ERR_NO_POWER`; `GET_PINS` reads all lines high except the probe (0). `GET_STATUS` reports firmware 0.3.0 and the git short hash of the build.

**Dev-kit wiring.** The EK-10M08E144 powers all FPGA I/O banks from one 3.3 V rail, and MAX 10 LVDS needs 2.5 V, so the kit's link is a **3.3 V LVTTL UART on its Arduino header**: kit D0 (J5.8, FPGA pin 74) = pod RX, with a weak pull-up; kit D1 (J5.7, pin 75) = pod TX. Wire Nucleo D1 (PG14, USART6_TX) → kit D0, kit D1 → Nucleo D0 (PG9, USART6_RX), and GND to GND (Arduino GND pins on both boards), with short wires (≤ 20–30 cm), each next to a ground. To test the LVDS transceiver and cable instead, put an SN65LVDS180 on each side (kit side: DE tied high, RE tied low) and run the pair between them.

Dev-kit LEDs: LED5 lights while good commands are arriving; with switch 2 off, LED1 = running on the internal clock, LED2 = target clock present, LEDs 3–4 = pod mode.

Suggested bring-up tests:
1. Test vectors above against the STM32 CRC unit (no hardware needed).
2. `ECHO` of a few known payloads; compare byte for byte.
3. `ECHO` with random lengths 0..64 and random payloads, thousands of round trips; count mismatches and time-outs.
4. Error recovery: send a corrupted CRC (expect a time-out, then the next good command works), a truncated message followed by idle, and a bad marker.
5. `GET_STATUS`, `GET_CLOCK` (expect clock absent, running on internal), `READ` 128 bytes (expect `0xFF`), and an unassigned code (expect an `ERR_UNKNOWN_CMD` response).
6. Round-trip latency for an 8-byte command (target ~40 µs total including turnaround; `docs/requirements.md` §6.3).

## 8. Open items affecting the handheld

- Command set v0.3 is defined in `protocol/pod-commands.md` and implemented on the pod (`modules/pod_cmd`). Command-level failures get an error response (code | 0x80, error word); link-level errors stay silent (§4).
- LVDS driver/receiver parts and fail-safe biasing (`docs/requirements.md` §9 item 1).
