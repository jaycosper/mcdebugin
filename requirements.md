# Project _McDebugin_

A simple, hand-held, modern, stand-alone alternative to the venerable Fluke 9010A Micro-System Troubleshooter. The focus is an easy-to-understand user interface and the common test features, not a full-fledged replacement product.

The device should be as easy to use as a DMM.

# 1. Product Overview

McDebugin has two parts, connected by a low-pin-count cable:

- **Handheld**: display, keypad, SD card, signature-analysis probe, and the user interface. It is the **master** of the link.
- **Pod**: plugs into the target board's CPU socket in place of the processor. It is the **slave** of the link. The pod does all level translation and generates every bus cycle on the target, timed to the target's clock.

Typical target: an 1980s arcade board with a Z80 in a 40-pin DIP socket. The user removes the CPU, plugs in the pod, and uses the handheld to:

- debug the board and test connectivity
- access the address, data and control busses
- read and write RAM, ROM and I/O
- read the state of the CPU pins
- measure the target clock
- run the board's own code with the pod acting as the CPU (emulation mode)

## 1.1 Scope

| Item | v1 | Future |
|------|----|--------|
| Target CPU | Z80 | 6502, 6809 and others, as new pods using the same handheld and command set |
| Max target clock | 10 MHz (6 MHz typical max; margin) | - |
| Emulation architecture | Serial pod (Option #2, see §2.3) | - |

The command set must stay CPU-generic (addresses, data, pins, modes) so that new pods need no new link protocol.

# 2. System Architecture

## 2.1 Block diagram

```
+--------------------------+     ~1 m cable     +---------------------------+
| Handheld (master)        |  link TX/RX pairs  | Pod (slave)               |
|  MCU (STM32 prototype)   |<==================>|  FPGA (MAX 10 prototype)  |
|  display, keypad, SD     |  probe level       |  level translators        |
|  probe front end (BNC)   |------------------->|  40-pin DIP plug          |
|  power                   |------ power ------>|  -> target CPU socket     |
+--------------------------+                    +---------------------------+
```

## 2.2 Work split

| Responsibility | Handheld | Pod |
|----------------|:--------:|:---:|
| User interface, display, keypad, SD storage | X | |
| Custom routines (scripts from SD that issue pod commands) | X | |
| Probe tip and analog front end (BNC, TTL threshold comparators) | X | |
| Logic-probe modes (high / low / pulsing / floating, transition count) | X | |
| Signature calculation, sampled in sync with bus cycles | | X |
| Bus-cycle generation, timed to the target clock | | X |
| Block operations (block read/write, fill, RAM test patterns, ROM CRC, looped tests) | | X |
| Target clock measurement | | X |
| Pin state capture, pin short test | | X |
| Free-running emulation (pod acts as the CPU) | | X |
| Watchdog kick and DRAM refresh while idle in test mode | | X |
| Stimulus for signature analysis (looped pod operations) | | X |

**Principle:** the link carries **commands and results, never individual bus timing**. A Z80 memory cycle at 6 MHz lasts 500 ns, far shorter than any link round trip. So the pod runs each cycle, and each block or test loop, locally against the target clock.

## 2.3 Emulation architecture decision

- **Option #1, Parallel (rejected):** the pod is only a breakout and level translator, and the handheld generates all signals over a wide cable. Rejected because it needs a 40+ conductor cable, and the handheld would have to meet bus timing in real time.
- **Option #2, Serial (selected):** a simple serial link between the handheld and the pod. All level translation and emulation happen on the pod (FPGA). New processor support means a new pod that speaks the same command set.

## 2.4 Prototype platforms

| Part | Prototype | Production |
|------|-----------|------------|
| Handheld MCU | STM32F429 (Nucleo-F429ZI) | TBD (design to STM32-class constraints: no LVDS, no SERDES; USART up to ~11 Mbit/s, SPI up to ~45 Mbit/s) |
| Pod FPGA | Intel MAX 10 10M08 (EK-10M08E144 kit); Efinix Trion T20 kit (T20F256) | Target: Efinix Trion T20F169I4 (9 x 9 mm, 0.65 mm pitch), room for test mode plus the T80 core; external SPI config flash; I2C expander and ADC for the slow signals and target voltage. See §9 item 14 |

# 3. Operating Modes (Pod)

## 3.1 Test mode (default)

The handheld starts every target bus activity. Each command runs one bus cycle or one block operation, which the pod executes locally.

- **Between commands the target bus is idle:** no bus cycles, and control signals inactive.
- **Optional idle behaviors**, user-selectable and board-dependent, saved per board profile on SD:
  - **Watchdog kick:** off, or a periodic write of a value to an address (I/O or memory), with a configurable period.
  - **DRAM refresh:** off (default), or continuous Z80 refresh cycles while idle.
- **Target inputs:** the pod honors `/WAIT` during cycles. It reports `/RESET`, `/INT`, `/NMI` and `/BUSREQ` as pin states.
- **No target clock:** test mode keeps working on the pod's internal clock (§5.1), so ROM/RAM can still be read on a board whose clock circuit is dead.

## 3.2 Emulation (Run) mode

The pod runs on its own and behaves exactly like the target processor: it resets and runs the board's own code at the target clock (for example, a Z80 core in the FPGA). Emulation follows the target clock strictly: if the target clock stops, emulation stops, as a real CPU would, and the pod reports the clock loss.

While emulation runs, the handheld polls and displays:
- status and mode
- target clock frequency
- live pin states

Handheld controls:
- **Stop:** return to test mode.
- **Breakpoints:** TBD (see §9). Most users have no source code for the target, so it is unclear how breakpoints would be used.

# 4. Handheld Requirements

## 4.1 Physical

| Specification | Value | Notes |
|---------------|-------|-------|
| Size | Approximately 100 mm W x 250 mm L x 50 mm T | - |
| Display | 3.5" 480 x 320 colour TFT, ST7796S controller on SPI: AITRIP 3.5" TFT module with iron frame (sold as "AITRIP 2PCS 3.5 Inches 480x320 TFT Touch Screen ... SPI ST7796S Driver for Arduino") | Connects on its 9-pin 0.1" single-row header, pins 1-9: GND, VCC (+5 V), SCL (SPI clock), SDA (SPI data in), RST, DC, CS, BL (backlight), SDA-0 (SPI data out, unused). Touch not used. Decided 2026-12-07 (was "less than 3 in"); wiring `handheld/docs/hw-spec.md` §2.4 |

## 4.2 Interfaces

| Specification | Value | Notes |
|---------------|-------|-------|
| Power | DC input < 10 W, power switch, indicator | Battery optional |
| SD card | Micro SD, size TBD | FW upgrades, custom routines, board profiles, ROM file storage |
| Keypad | 25-key numpad style (§4.3) | Mechanical preferred |
| Probe | Standard bayonet coax (BNC) | Oscilloscope compatible. Front end: TTL high/low threshold comparators (detects floating/invalid levels); digital level forwarded to the pod over the cable for signature analysis (§8.1) |
| Pod connection | Low-pin-count cable, ~1 m (§6) | - |
| LEDs | Unit power, target power, SD access, target clock lock, pod link status | 5 |

## 4.3 Keypad layout (25 keys, numpad style)

| F1 | F2 | F3 | F4 |
|----|----|----|----|
| D | E | F | a0 |
| A | B | C | a1 |
| 7 | 8 | 9 | a2 |
| 4 | 5 | 6 | a3 |
| 1 | 2 | 3 | a4 |
| 0 | | ESC | a5 |

- The zero key is double width.
- a3–a5 form one tall ENTER key.
- a0–a2 are single keys, assigned from: CLEAR, STATUS/CONTROL, MORE, RUN, STOP *(TBD: final assignment)*.

# 5. Pod Requirements

| Specification | Value | Notes |
|---------------|-------|-------|
| Target connection | Plugs directly into the target's 40-pin DIP CPU socket via machined pins | Socket may be needed on the target board |
| Board size | May overhang the 40-pin DIP footprint (~52 x 15 mm), up to ~75 x 25 mm, if it clears neighboring parts | - |
| Height | Socket + pod < 15 mm | To fit between board stacks |
| Supported CPU (v1) | Z80 (40-pin DIP) | Other pinouts via future pods |
| Target clock | DC to 10 MHz | 6 MHz typical maximum |
| I/O | All CPU pins bidirectional, +5 V capable | +5 V *tolerant* may not be enough; must drive TTL levels |
| Hi-Z | Data pins (and all outputs when target power is absent) | - |
| Power | Auto-select: powered from the handheld over the cable, senses target +5 V | Reports target voltage; must not back-power an unpowered target |
| Probe input | Digital probe level from the handheld, sampled once per bus cycle for signature analysis | Fixed cable delay (~15–20 ns) compensated by the sample point; up to ~3.3 MHz sample rate (3-T-state cycles at 10 MHz) |

## 5.1 Target clock and bus timing

Design note: `fw/generic-pod/docs/clocking.md`.

| Specification | Value | Notes |
|---------------|-------|-------|
| Clock monitoring | Detect the target clock, measure frequency and variation, detect loss and glitches; report all of them | Feeds the "Clock" function (§8) and the target-clock LED |
| Clock source | **Auto** (default), **Target**, or **Internal**; selected from the handheld | Auto: use the target clock; fall back to internal when no target edge arrives within a time-out, and tell the handheld |
| Internal clock | Programmable frequency, range TBD (e.g. 0.5–10 MHz) | Used by test mode only; emulation always follows the target clock |
| Bus timing | Meets Z80 AC timing (outputs, input setup/hold) referenced to the target clock edges, at all supported clock rates | Pod output delay from a target clock edge is expected to be ~45–60 ns, inside the Z80H datasheet maxima (to be verified, §9 item 13) |
| Operation without target clock | Test mode fully functional on the internal clock | - |

# 6. Handheld ↔ Pod Link

## 6.1 Link requirements

| Requirement | Value |
|-------------|-------|
| Topology | Point-to-point; handheld is master, pod is slave |
| Protocol model | Strict request/response, **poll-only**: the pod never sends unsolicited messages. One command outstanding at a time. |
| Cable length | ~1 m |
| Cable conductors | Low pin count: link pairs + probe level pair (handheld→pod) + power/GND (target ≤ 10 conductors) |
| Physical layer | **UART over LVDS, 10 Mbit/s**, 8N1, full duplex: 2 pairs (handheld TX → pod RX, pod TX → handheld RX) |
| Handheld side | STM32 USART (APB2 USART1/6, OVER8=1) + DMA, through external LVDS driver/receiver ICs (the STM32 has no LVDS I/O). 10 Mbit/s exact needs PCLK2 = 90 MHz (SYSCLK 180 MHz); at 168 MHz the nearest rates are 10.5 or 9.33 Mbit/s |
| Pod side | FPGA native LVDS I/O, no transceivers; UART receiver oversamples on sys_clk |
| Framing | Message boundaries by idle gap (USART idle-line detect on the handheld) plus header marker/length |
| Integrity | Every message CRC-protected; link must recover from a lost or corrupted message without a power cycle |
| Message format | Header (marker, payload length, tag, cmd/rsp code) + up to 256 B payload (128 B of memory data per READ/WRITE) + CRC-32/MPEG-2 (matches the STM32 hardware CRC unit) |

## 6.2 Performance requirements

These set the link rate. Block operations run on the pod, so only commands and results cross the link.

| Function | Requirement | Link traffic |
|----------|-------------|--------------|
| ROM CRC, 64 KB | < 1 s end to end | 1 command, 1 result. Bounded by target bus speed (64 K cycles ≈ 33 ms at 6 MHz), not by the link |
| ROM dump, 64 KB to the handheld (save to SD) | < 2 s end to end | 512 messages x 136 B ≈ 70 KB pod→handheld, plus 512 small requests |
| Single read/write (keypad entry) | Feels instant: < 10 ms round trip | ~8–16 B each way |
| Status poll during emulation | ≥ 10 Hz (20 Hz preferred) | ~16 B each way per poll |
| Live pin display | ≥ 10 Hz refresh | ~16 B each way per poll |
| RAM test | Bounded by target bus speed | 1 command, 1 result (plus failure list) |
| Scripted single commands (custom routines issuing one read/write/pin-state per command) | As fast as practical: ~20,000 round trips/s | ~24 B per round trip; round-trip time sets the rate, not throughput |

## 6.3 Derived link rate

- **Throughput minimum:** the ROM dump is the most demanding throughput item. At ~10 line bits per byte (UART framing), 70 KB is ~0.7 Mbit. With per-message turnaround and SD write time inside the 2 s budget, the link needs ≥ 1 Mbit/s.
- **Round-trip latency:** scripts that issue many small commands are limited by round-trip time, so a faster link helps directly:

| Link rate | Small round trip (~24 B) | Block round trip (12 B cmd + 136 B rsp) | 64 K single reads by script |
|-----------|--------------------------|------------------------------------------|-----------------------------|
| 1 Mbit/s | ~0.26 ms | ~1.5 ms | ~17 s |
| 3 Mbit/s | ~0.10 ms | ~0.5 ms | ~7 s |
| **10 Mbit/s** | **~0.04 ms** | **~0.17 ms** | **~3 s** |

(UART 10 bits/byte plus ~20 µs handheld/pod turnaround.)

- **Decision:** 10 Mbit/s, the fastest UART rate an STM32F429 supports.
- **Per-cycle pin capture is not a link requirement:** 40 pins on every bus cycle is ~80+ Mbit/s. If needed, the pod captures into its block RAM and the handheld reads the buffer afterward.

**Physical layers considered:**

| Option | Pairs | Max rate (STM32F429) | Notes |
|--------|-------|----------------------|-------|
| **UART over LVDS (selected)** | 2 (TX, RX) | ~10–11.25 Mbit/s | Full duplex, simple; idle gaps give message framing |
| SPI over LVDS transceivers | 4 (SCK, MOSI, MISO, CS) | ~20–45 Mbit/s | Master-initiated only (fits poll-only); more pairs; pod must have the response ready |
| Current pod firmware: 250 Mbit/s soft-LVDS, 8b10b | 2+ | n/a | **Not drivable by an STM32**; would need an FPGA/bridge in the handheld |

# 7. Command Set (initial)

Encoding (codes, payload layouts, error responses): `docs/pod-commands.md`.

Common to all target CPUs. The pod answers every command with exactly one response.

| Command | Parameters | Response |
|---------|------------|----------|
| GetPodStatus | - | Pod type/CPU, FW version, mode, target voltage, clock present/frequency, emulation state |
| GetPodMode / SetPodMode | mode (test, emulation, stop) | Current mode |
| SetIdleOptions | watchdog kick (enable, address, space, value, period), DRAM refresh (on/off) | Ack |
| GetPinState | - | All pin levels |
| GetClock | - | Target clock frequency and variation |
| ReadMem / ReadIO | address, count (≤ max payload) | Data |
| WriteMem / WriteIO | address, count, data | Ack |
| Fill | space, address range, value | Ack |
| RamTest | address range, sub-tests, loop (once / N passes / until stopped), stop-on-error | Single pass: pass/fail, first N mismatches (address, expected, actual). Looped: ack, then progress via GetTestStatus |
| RomCrc | address range, loop (once / N passes / until stopped) | Single pass: CRC-32. Looped: ack, then progress via GetTestStatus |
| ReadLoop | space, address range, count or until stopped | Ack; pod reads the range repeatedly (scope/probe stimulus, intermittent-fault hunting) |
| WriteLoop | space, address range, data pattern, count or until stopped | Ack; pod writes the range repeatedly (scope/probe stimulus) |
| GetTestStatus | - | Running/done, pass count, error count, last/first errors, CRC per pass and whether it changed |
| StopTest | - | Final status |
| PinShortTest | - | Pins found shorted or stuck |
| SignatureStart | stimulus (one of the looped operations above), sample point, optional address-qualified start/stop | Ack; pod samples the probe level once per qualified bus cycle into the 16-bit LFSR |
| GetSignature | - | 16-bit signature (raw and HP 4-character form), cycles sampled, stable/unstable across passes |
| SetBreakpoint / ClearBreakpoint | *TBD (§9)* | - |

# 8. Functions and Tests

- **Clock**
    - Detect and report the target clock frequency and variation
    - Report "no clock detected"; offer to continue on the pod's internal clock
    - Report clock glitches (pulses shorter than the minimum Z80 clock high/low time)
- **Read/Write** at any address, memory or I/O space:
    - RAM, ROM, switches, I/O ports, sound ports, etc.
- **RAM (read/write)**
    - Short test, long test, user-specified range
    - Sub-tests: walking 0's, walking 1's, random write/read
    - Report failures/mismatches (address, expected, actual; failing bit points to the bad IC)
    - **Loop test over a range:** run once, N passes, or until stopped. Option to stop on the first error or keep going and count errors. Handheld shows pass count and error count live.
- **ROM (read-only)**
    - Read and calculate CRC-32 (on the pod)
    - User-specified range
    - **Loop test over a range:** read and CRC the range repeatedly (once, N passes, or until stopped). Flag any pass whose CRC differs from the first pass (intermittent ROM, socket, or bus fault).
    - Save a ROM file to SD
    - *TBD: compare a ROM against a file on SD*
- **Read/write loops (stimulus)**
    - Repeatedly read or write an address or range, until stopped
    - Gives a steady stimulus to trace with a scope or the probe (chip selects, decoders, buffers)
- **Signature analysis with the probe** (see §8.1)
- **Logic probe** (handheld only, no bus sync): high / low / pulsing / floating, transition count
- **Pins**
    - Display live status of pins, including interrupt/NMI and reset
    - Test for shorts
- **Run (emulation) mode**
    - Reset the target and start free-running emulation; the pod behaves as the target processor
    - Handheld shows status, clock frequency, mode and live pins; Stop returns to test mode
    - Breakpoints: TBD (§9)
- **Board profiles** (SD): watchdog kick settings, DRAM refresh option, named address ranges for tests
- **Custom routines**
    - Scripts loaded from SD and interpreted on the handheld; they issue pod commands
    - Board-specific tests or pre-test configuration
    - User-defined test groupings or automations
    - *TBD: scripting language*

## 8.1 Signature analysis

**Purpose:** find bad ICs and broken or shorted traces. The user probes nodes on the board while the pod drives a repeatable stimulus. A node whose signature differs from a known-good board is bad. The fault is the first IC whose inputs are good and whose output is bad. A stuck or shorted trace shows a fixed signature (e.g. `0000`, or the stuck-high value).

**How it works:**
1. **Stimulus:** the pod repeats a deterministic sequence of bus cycles, using any looped pod operation: ROM read sweep, RAM write/read loop, full address sweep, or single-address read/write loop.
2. **Gate:** the stimulus operation itself starts and stops the measurement window, so the user does not choose start/stop signals. Address-qualified start/stop is an advanced option.
3. **Sampling:** the handheld's probe front end turns the tip voltage into a digital level and sends it over a dedicated cable pair to the pod. The pod samples that level at a fixed point in each qualified bus cycle, compensated for the fixed cable delay.
4. **Signature:** samples shift into a 16-bit LFSR using the HP 5004A polynomial (x¹⁶+x¹²+x⁹+x⁷+1). The result is shown in HP's 4-character form (`0-9 A C F H P U`). The pod repeats the window and flags a signature that changes between passes (unstable node).

**Why the pod computes the signature:** the pod generates every bus cycle, so it alone knows exactly when to sample. This avoids sending a ~3.3 MHz sync strobe to the handheld MCU and sampling there.

**Usage modes:**
- **Learn / compare (v1):** run a stimulus on a known-good board, learn signatures node by node, and save them to the board profile on SD. On a faulty board, compare against the saved values. Needs no service-manual data.
- **Manual-compatible signatures (later):** match the printed signatures in service manuals (e.g. Atari) by reproducing their exact stimulus (e.g. Z80 NOP free-run) with their start/stop/clock settings. Needs one setup per board family.
- **Pulse injection (TBD):** the probe drives short pulses into a node, e.g. to clock a latch or check a stuck line. Needs a driver on the handheld and a probe tip safe to drive into the board.

Reference: https://arcarc.xmission.com/Web%20Archives/ionpool.net%20(Dec-31-2020)/arcade/signature_analysis/How_Atari_Signature_Analysis_Works.html

# 9. Open Items

| # | Item | Notes |
|---|------|-------|
| 1 | Link implementation | **Decided:** UART over LVDS at 10 Mbit/s (§6). Pod side implemented (`uart_phy`, 125 MHz sys_clk with a fractional bit timer; idle gap ≥ 40 bit times = message boundary, so the handheld must send each message without pausing that long). Remaining: handheld LVDS driver/receiver parts. Pod side needs no fail-safe bias: it is powered by the same cable, so the handheld must keep its drivers enabled whenever it powers the pod (`fw/generic-pod/docs/pod-hardware.md`). |
| 2 | Breakpoints in emulation mode | TBD. Users mostly lack target source code and are looking for bad ICs and broken/shorted traces, so the use case is unclear. Revisit if a concrete use appears. |
| 3 | Signature analysis details | Probe front-end design (thresholds, input protection, floating detection); pod sample point vs cable delay; manual-compatible stimulus setups (later); pulse injection (TBD) |
| 4 | Z80 core for emulation mode | Fit in the pod FPGA with the test-mode logic (pod logic ≈ 5.9K LEs + T80 ≈ 2.2K; 10M16 = 15.8K LEs) |
| 5 | Cable and connector | Conductor count and type (ribbon, twisted pair), connector at each end, pod-side connector size |
| 6 | Production MCU and FPGA | Prototype on STM32F429 and MAX 10 10M08 |
| 7 | SD card size | - |
| 8 | Keypad a0–a2 key assignment | From CLEAR, STATUS/CONTROL, MORE, RUN, STOP |
| 9 | Scripting language for custom routines | - |
| 10 | Battery | Optional; decide for v1 or later |
| 11 | Level translation | **Decided:** five SN74LVC245A (3.3 V, 5 V-tolerant TTL inputs; supply regulated from the target's +5 V, so they are Hi-Z with the target off) + a 74LVC1T45 (3.3 V / 5 V) for CLK; one DIR + OE_n per 245A (`fw/generic-pod/docs/pod-hardware.md`) |
| 12 | Drive the target CLK line when the target clock is absent | Would feed other board logic that needs the clock (e.g. `/WAIT` generators). Risk of fighting an oscillator stuck at a level: needs a series resistor and is off by default. In or out of v1? Hardware ready: CLK has its own 74LVC1T45 with a full 5 V swing and a 33 Ω series resistor |
| 13 | Bus timing margins | Verify the pod's clock-to-output and input-sampling budget against the Zilog Z80 datasheet AC tables. Add an optional programmable output delay if a board depends on real-Z80 minimum delays |
| 14 | Pod FPGA and Z80 core | **Decided 2026-12-06: Efinix Trion T20F169I4** (19,728 LEs; pod + T80 = 47 %), between the DIP rows (no overhang). Earlier: MAX 10 10M08 (too small for test mode + T80 ≈ 8,200 LEs), 10M16SAU169 (still built), Trion T13F169 (71 %, 3 spare pins). Pins saved by an I2C I/O expander (slow translator/board controls) and an I2C ADC (target voltage). `fw/generic-pod/docs/pod-hardware.md`, `fw/generic-pod/efinix/README.md`. Measured on 10M08: A-Z80 1,837 LEs vs T80 2,237 LEs; T80 chosen (synchronous, clock enables) |
| 15 | Z80 instruction verification (ZEXDOC / ZEXALL) | **Deferred (2026-12-07).** RUN mode's bus behaviour is tested (`sim-pod_core` tests 21–23), but not that every instruction computes the right results and flags under the pod's target-clock enables. Run Frank Cringle's ZEXDOC (documented flags; ZEXALL adds the undocumented bits 3/5 of F) from the target board model, with a small CP/M BDOS stub at address 5 printing through an I/O port. Several billion T-states: a quick subset of instruction groups in `make sim`, the full run as a separate target or on hardware. Also still untested: interrupt modes 0 and 2. `fw/generic-pod/docs/emulation.md` §9 item 1, §13 |
