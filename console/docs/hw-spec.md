# Console hardware specification

Hardware decisions for the McDebugin console (the link master). Product requirements are in
`../../docs/requirements.md`; the link protocol in `../../protocol/pod-link-protocol.md`. Prototype MCU
board: ST Nucleo-F429ZI (STM32F429ZI, 180 MHz).

Status of each item: **Decided**, **Proposed** (needs review or hardware check), **Open**.

## 1. Pod link physical layer

### 1.1 Summary

| Item | Value | Status |
|------|-------|--------|
| Signalling | UART 10 Mbit/s 8N1 over LVDS, 2 pairs, full duplex (`docs/requirements.md` §6) | Decided |
| Console transceiver | **TI SN65LVDS180**, one per console (1 driver + 1 receiver) | Decided 2026-12-01 |
| Pod side | MAX 10 native LVDS I/O, no transceiver | Decided (pod design) |
| Termination | 100 Ω differential across each receiver input, at the receiver | Decided |
| Pod power | Console supplies +5 V on the cable through an MCU-controlled load switch; link driver on whenever the pod is powered (§1.8) | Proposed 2026-12-05 |
| Cable | 10-pin JST GH, pinout from the pod design (§1.8) | Proposed (pod design) |
| Probe-level pair | Second LVDS driver, console → pod (§1.7) | Open |
| Bench bring-up | EK-10M08E144 dev kit: 3.3 V UART on the Arduino header, then an SN65LVDS180 pair over Cat5e (§1.6) | Decided 2026-12-05 (pod side) |

### 1.2 The rate the console can actually use

The STM32 has no LVDS I/O. The transceiver only converts the USART's 3.3 V logic signals, so the
link rate is limited by the STM32 peripheral, not by the LVDS part:

| STM32F429 peripheral (SYSCLK 180 MHz) | Kernel clock | Max rate |
|---|---|---|
| USART1/6, OVER8 = 1 (used: USART6) | PCLK2 = 90 MHz, fck / 8 | 11.25 Mbit/s |
| USART2/3/4/5/7/8, OVER8 = 1 | PCLK1 = 45 MHz | 5.625 Mbit/s |
| SPI1/4/5/6, master | PCLK2 / 2 | 45 Mbit/s |

The link runs at 10 Mbit/s (BRR = 0x11 at 90 MHz, exact). Even the SPI alternative (§6 of the
requirements, rejected) tops out at 45 Mbit/s.

### 1.3 Why the SN65LVDS180

Datasheet: TI SLLS301R (Jan 2016), shared with SN65LVDS050/051/179.

- **Bandwidth margin.** It is specified at 150 Mbit/s full duplex (400 Mbit/s for the driver
  alone). That is 15× the link rate and 13× the fastest STM32 USART rate. A 10 Mbit/s bit lasts
  100 ns. The part adds 1.7 ns (driver) + 3.7 ns (receiver) typical delay (2.7 + 4.5 ns max), and
  1 m of cable adds about 5 ns. These delays are the same in both directions and do not affect
  the UART, which only needs the bit width preserved. Skew and jitter in the transceiver are a
  few % of a bit at most.
- **Exactly the right channel count.** One driver plus one receiver per package matches the
  link's two pairs, so one chip per console.
- **Single 3.3 V supply**, LVTTL logic side. D, DE and RE are 5 V-tolerant (6 V absolute max),
  but are driven from 3.3 V here.
- **Enable pins (the reason to choose it over the SN65LVDS179).** DE (active high) turns the
  driver off, and RE (active low) puts R in high impedance. With R off, the STM32's pull-up on
  PG9 holds USART6 RX idle-high, so a powered-down or disabled link cannot produce framing
  garbage. With the driver off, nothing drives the cable while the pod is unplugged or the
  console is idle. The 179 has no enables (8 pins), which is its only difference.
- **Open-circuit fail-safe.** When A/B are open (cable unplugged), 300 kΩ pull-ups to VCC and a
  ~2.3 V detector force R high, which is UART idle. Per the datasheet, the 100 Ω termination does
  not defeat it when it sits directly across A/B. It does **not** cover a shorted pair, or a
  driven-but-idle state with VID = 0: the output is undefined there.
- **Standard LVDS levels.** VOD is 247/340/454 mV (min/typ/max) into 100 Ω, with VOC 1.2 V typ.
  The receiver accepts common mode from 0.025 V to 2.375 V with ±100 mV thresholds. This matches
  MAX 10 LVDS inputs and outputs, and tolerates about ±1 V of ground shift between console and
  pod (TI's design example).
- **Low power.** 9 mA typical (12 mA max) with both directions on, 0.5 mA with both disabled.
- **Hand-solderable package.** SOIC-14 (D) or TSSOP-14 (PW), so it fits a SOIC-14 to DIP adapter
  for a prototype. No Adafruit or SparkFun LVDS breakout exists.

**Correction to an earlier note.** The SN65LVDS180 was first chosen for "higher bandwidth (up to
400 Mbit/s)". The datasheet gives the 179 and 180 the same rating: 150 Mbit/s full duplex,
150 Mbit/s receiver only, 400 Mbit/s driver only. The 180 is kept for its enable pins. Bandwidth
was never a constraint (§1.2).

### 1.4 Alternatives considered

| Option | Verdict |
|---|---|
| SN65LVDS179 (same die, 8 pins, no enables) | Works; dropped for lack of enables (§1.3) |
| SN65LVDS1 + SN65LVDS2 / SN65LVDT2 (separate driver and receiver, SOT-23-5) | Works; two packages instead of one; LVDT2 has internal 110 Ω termination |
| SN65LVDS050/051 (dual driver + dual receiver) | 100 Mbit/s, twice the channels; only useful if the probe-level pair (§1.7) moves into the same package |
| RS-422/485 transceivers | Not LVDS levels (the pod FPGA receives LVDS natively); common 10 Mbit/s parts have no margin |
| Direct 3.3 V single-ended over the 1 m cable | Reflections, ground shift against a noisy target, EMI. Bench use only (§1.6) |
| Faster LVDS parts or SerDes | No benefit: the STM32 USART is the limit. A faster link needs a different console architecture (FPGA bridge), which `docs/requirements.md` §6 rejected |

### 1.5 Connections (Nucleo-F429ZI prototype)

SN65LVDS180 pins (D/PW package):

| Pin | Name | Connect to |
|---|---|---|
| 1, 8 | NC | GND (datasheet recommendation) |
| 2 | R | PG9, USART6_RX (internal pull-up enabled in firmware) |
| 3 | RE (active low) | **PF14** (Zio D4, CN10 pin 8), plus 10 kΩ pull-up to 3.3 V |
| 4 | DE | **PF15** (Zio D2, CN10 pin 12), plus 10 kΩ pull-down to GND |
| 5 | D | PG14, USART6_TX |
| 6, 7 | GND | GND |
| 9, 10 | Y, Z | cable pair "console → pod" (Y = +) |
| 11, 12 | B, A | cable pair "pod → console" (A = +), 100 Ω across A–B at the pins |
| 13, 14 | VCC | 3.3 V; 0.1 µF at the pins (plus 1 µF nearby) |

- **Enable pins (Decided 2026-12-01):** DE = PF15 (Zio D2), RE = PF14 (Zio D4). Both are plain
  I/O in UM1974 rev 11 Table 17 (NUCLEO-F429ZI), with no on-board function (not Ethernet, USB,
  LEDs or ST-LINK). They sit next to D0/D1 (PG9/PG14) on CN10, so all four link signals share one
  header row. Avoid PG11/PG13 (Ethernet RMII via SB183/SB182) and PG6/PG7 (USB).
- **Reset state:** the STM32 pins float from reset until `pod_uart_init()`. The 10 kΩ pull-down
  on DE and pull-up on RE keep the transceiver fully off until the firmware takes over.
- **Firmware control** (`bsp/nucleo_f429zi/src/pod_uart.c`):
  - `pod_uart_init()` sets both pins to "off" before they become outputs.
  - `pod_uart_link_enable(true)` turns on the receiver, waits 10 µs, then turns on the driver. TX
    idles high, so the pod sees a clean idle line. It then discards anything received during the
    switch. `false` reverses the order.
  - The `console` image enables the link at boot. The command `link [on|off]` /
    `link tx|rx on|off` switches the enables and shows their state.
  - Pod power (§1.8, `modules/pod_power`) switches the transceiver with the cable +5 V: on
    before the load switch, off after it. `link off` / `link tx off` are refused while the pod is
    powered.
- **Polarity:** keep + to + across the cable. If a pair is swapped, the UART sees inverted data
  (a constant break). The pod FPGA could invert in logic, but the fix belongs in the wiring.
- **Pod side** (`pod/docs/pod-hardware.md` decision 9): the FPGA's bank 3 LVDS I/O at
  VCCIO 2.5 V, no transceivers, 100 Ω across each receive pair at the FPGA (MAX 10 has no on-chip
  LVDS termination). The pod's true-LVDS transmitter drives the SN65LVDS180 receiver directly.
  **The pod has no fail-safe bias** on its LVDS receivers. That is safe only because the pod is
  powered from the same cable: its receivers are never live while the cable is unplugged. The
  catch moves to the console, which must drive the "console → pod" pair whenever the pod is
  powered (§1.8).

### 1.6 Bench bring-up with the dev kit

The EK-10M08E144 cannot do LVDS: one 3.3 V rail feeds all its I/O banks, and MAX 10 LVDS needs
2.5 V (kit user guide 812857, Power Solution 1). So the kit's link is a **3.3 V LVTTL UART on its
Arduino header** (`protocol/pod-link-protocol.md` §7 "Dev-kit wiring", pod commit 3c1ad20). Parts:
`pod/docs/bench-bom.md`.

| Signal | Nucleo-F429ZI | EK-10M08E144 |
|---|---|---|
| Console → pod | D1 = PG14, USART6_TX (CN10) | D0 = J5.8, FPGA pin 74 (pod RX, weak pull-up) |
| Pod → console | D0 = PG9, USART6_RX (CN10, pull-up) | D1 = J5.7, FPGA pin 75 (pod TX) |
| Ground | GND (Arduino GND pins) | GND (Arduino GND pins) |

**Step 1, direct wiring.** Male-to-male jumpers, short (≤ 20–30 cm), each next to a ground wire
(twisted pair or adjacent ribbon conductors). Optional 22–33 Ω series resistor at each TX to damp
ringing. This tests the protocol and the whole command set end to end. The console image needs
no change: it drives PG14/PG9 directly, and the transceiver enables on PF15/PF14 then go nowhere.
Expect all bring-up tests to pass, including 4 and 5, which fail on the PG14 → PG9 loopback.

**Step 2, LVDS.** An SN65LVDS180 on each side, wired as §1.5 on the console, and on the kit side
with DE tied high and RE tied low (D = kit D1, R = kit D0). 100 Ω across each receiver's A–B at the
receiver; a 1 m Cat5e cable on RJ45 breakouts, one twisted pair per direction, + to + throughout.
Also connect the two boards' grounds (a spare Cat5e pair, or the shared USB host). This tests the
console transceiver, its enables, the termination and the cable. The pod's native LVDS receivers
(and the fail-safe question of §1.8) can only be tested on the real pod board.

Loopback test of the STM32 alone, no kit: jumper PG14 → PG9 (README "Nucleo-F429ZI bring-up").

### 1.7 Open items

- **Probe level pair** (console → pod, `docs/requirements.md` §8.1): the pod has the receiver
  (`i_probe`, bank 3, 100 Ω at the FPGA; cable pins 9/10), so the console needs a second LVDS
  driver. Options: an SN65LVDS1 (single driver, SOT-23-5, simplest), a second SN65LVDS180 with
  its receiver disabled, or one SN65LVDS050 for both link directions plus the probe (2 + 2,
  100 Mbit/s). Like the link driver, it must drive whenever the pod is powered, because the pod's
  probe input has no fail-safe either. Leaning SN65LVDS1; decide with the probe front end.
- **Cable** (`docs/requirements.md` §9 item 5; pod open issue 4): conductor type (twisted-pair ribbon
  vs round shielded), 100–120 Ω pairs with termination within 10 % of the cable impedance
  (datasheet), and the console-end connector. The pinout is fixed by the pod (§1.8).
- **Pod power budget** (pod open issue 3): not estimated yet. It sets the load switch's current
  limit and the console's 5 V supply (and battery, `docs/requirements.md` §9 item 10).
- **ESD protection** at the cable connector: the SN65LVDS180's bus pins are not rated for
  connector-level ESD. Choose a low-capacitance TVS array (open).
- **Clock accuracy:** this Nucleo's probe runs J-Link OB firmware, which provides no 8 MHz MCO,
  so SYSCLK comes from the 16 MHz HSI (factory-trimmed to about ±1 % at 25 °C, much wider over
  temperature). The 10 Mbit/s UART tolerates a few % of total error between both ends, so this is
  fine on the bench. The console design needs a crystal (HSE) anyway. On the Nucleo (UM1974 §HSE
  clock), HSE can come back in two ways:
  - Feed an external 8 MHz clock into PH0. The firmware's HSE-bypass mode works unchanged.
  - Fit the X3 footprint: 8 MHz, 8 pF, 20 ppm (NX3225GD-8.000M recommended), with C37/C38, SB8
    and SB9 ON, SB149 OFF. The firmware then needs HSE crystal mode (HSEBYP off), which is not
    implemented yet.
- **Pod detect:** with the USB-C cable option, the pod's Rd on CC (§1.8); with the JST GH cable,
  a GET_STATUS after power-up. The console keeps the driver on while the pod is powered, whether
  or not one answers. A load-switch fault (short or overcurrent on the cable) shows on FLT.

### 1.8 Pod power and cable

The pod has no power of its own (`pod/docs/pod-hardware.md` decision 7): the console
supplies +5 V on the cable, and the pod regulates 3.3 V and 2.5 V from it. The pod never runs
from the target's +5 V (pod open issue 1 proposes cable-only power for v1).

**Rule: the "console → pod" LVDS drivers (link and probe) are on whenever the cable +5 V is
on.** The pod has no fail-safe bias, so a powered pod with an undriven input sees an undefined
level: noise on the link input decodes as garbage bytes, and on the probe input as false
signature edges.

The DE pull-down alone cannot meet this rule if the cable +5 V is always on: from reset until
`pod_uart_init()`, and during any `link off`, the pod would be powered with its input floating.
So the console switches the pod's power (Proposed 2026-12-05; pins and firmware done 2026-12-06):

- **Load switch** on the cable +5 V, for example TI TPS2553 (active-high EN, resistor-set current
  limit, open-drain FLT; check its limit range and reverse-current behaviour in the datasheet
  before committing). Set the limit from the pod power
  budget (§1.7), at most 1 A (the GH contact rating). The limit also protects the console against
  a damaged cable or pod.
- **EN on PE13 (Zio D3, CN10 pin 10) with a 10 kΩ pull-down**, so pod power is off from reset,
  like DE. **FLT on PE11 (Zio D5, CN10 pin 6)** with the internal pull-up (low = fault). Both are
  TIM1 pins with no on-board function in UM1974 rev 11 Table 17 (and not in Table 11, Ethernet).
- **Order:** power on = RE on, DE on (TX idles high), then EN on; then wait 200 ms for the pod's
  FPGA configuration (`POD_POWER_CONFIG_WAIT_US`; to be measured on the pod board), then
  GET_STATUS. Power off = EN off, wait 50 ms for the cable +5 V to decay, then DE off. With this
  order, an undriven pod input is never powered.
- **Firmware** (done 2026-12-06): `modules/pod_power` (portable, unit-tested order, detection and
  fault latch) over `bsp/nucleo_f429zi/src/pod_power_hw.c`. Console: `power [on|off|auto]`;
  `power` alone shows EN, FLT and both CC voltages. Modes: `on` powers the pod regardless of CC
  (bench default, `POD_POWER=on`), `auto` only while a pod is detected on CC (below), `off`. A
  fault on FLT while on turns the power off and latches until the next `power` command; the status
  screen shows PWR FAULT. `link off` is refused while the pod is powered. Not yet tried with a
  real load switch: on the Nucleo, EN and FLT go nowhere until one is wired.

**USB-C cable option (on trial from 2026-12-06).** The bench is moving to the USB-C cable of
`pod/docs/pod-hardware.md` decision 10 (bench parts and wiring:
`pod/docs/bench-bom.md` §B2). The console end then adds pod detection on CC:

- **Rp 56 kΩ from each of CC1 and CC2 to 3.3 V** at the console connector (USB Type-C "default
  power" source). CC1 → **PA3** (Zio A0, CN9 pin 1, ADC1_IN3), CC2 → **PC0** (Zio A1, CN9 pin 3,
  ADC1_IN10); neither is shared with Ethernet in UM1974 Table 11. The pod has Rd 5.1 kΩ to GND on
  both CC pins; through a cable only one CC line arrives, the other is open or Ra (~1 kΩ, a
  powered-down e-marker).
- **Thresholds** (`pod_cc_classify()`): < 150 mV Ra, 150–1600 mV Rd (a pod), > 1600 mV open.
  With tolerances (Rp ±20 %, Rd ±10 %, 3.3 V ±5 %) Rd reads 200–386 mV (275 mV nominal) and Ra at
  most 90 mV. A pod is present while either line reads Rd, debounced over two 100 ms readings.
  The ADC samples 480 cycles (21 µs) for the 56 kΩ source; 4 samples are averaged.
- **No +5 V into a charger or laptop:** they show Rp, not Rd, so `auto` never turns the switch
  on. A phone (a USB sink, Rd) would be powered, at the default USB current that 56 kΩ advertises.
- **Wrong cable:** a USB 2.0-only (charging) cable carries CC but no SuperSpeed pairs, so the pod
  is detected and powered but never answers; the status screen then says "use a full-featured
  cable".
- **Without Rp** (the Nucleo as it is) PA3/PC0 float at about 1 V, which classifies as Rd: use
  `power on` until the resistors are fitted.
- Pin use at the console's USB-C receptacle follows bench-bom §B2 (console end column): link
  console → pod on D+/D− (SN65LVDS180 Y/Z), pod → console on RX1± (SN65LVDS180 A/B, 100 Ω
  across; 100 Ω across RX2±), probe on TX1± and TX2± (two drivers, not built), VBUS = load switch
  output (not connected on the bench, where both boards have their own supply), GND.

Cable connector with the JST GH option (pod design decision 10): 10-pin JST GH, 1.25 mm, latching,
1 m. The console end uses the same pinout:

| Pin | Signal | Console side | Pin | Signal | Console side |
|-----|--------|---------------|-----|--------|---------------|
| 1 | +5 V | load switch output | 6 | Link TX+ (pod → console) | SN65LVDS180 A (pin 12) |
| 2 | GND | | 7 | Link TX− | SN65LVDS180 B (pin 11) |
| 3 | Link RX+ (console → pod) | SN65LVDS180 Y (pin 9) | 8 | GND | |
| 4 | Link RX− | SN65LVDS180 Z (pin 10) | 9 | Probe+ | probe driver + |
| 5 | GND | | 10 | Probe− | probe driver − |

## 2. Display

### 2.1 Summary

| Item | Choice | Status |
|------|--------|--------|
| Product display | AITRIP 3.5" 480 × 320 ST7796S SPI TFT module (iron frame) on its 9-pin header (§2.4); the same module type as the bench display. Touch not used | Decided 2026-12-07 (`docs/requirements.md` §4.1) |
| Bench display | 3.5" 480 × 320 ST7796S SPI TFT module (§2.4) | Working 2026-12-06; default build |
| Bus | SPI1 transmit-only on CN7, mode 0, 11.25 MHz (§2.2) | Decided |

The firmware keeps the panel behind `display_t` (`modules/display`): a driver provides
fill-rectangle, 1-bit blit and flush, and everything above (text, the status screen in
`modules/ui_status`) uses only those. The serial bus (SPI + D/C + reset) is a `display_bus_t` from
the board (`bsp/nucleo_f429zi/src/lcd_spi.c`). A TFT on the same kind of bus (ILI9488, ST7796,
ILI9341) needs only a new driver module and a `src/screen_<panel>.c`; the bus pins can stay.
Details: `display.md`.

### 2.2 SPI display bus pins (Nucleo-F429ZI)

The panel bus is SPI1 plus three GPIOs, all on CN7 (right-hand Zio connector, upper part). Pin
numbers from UM1974 Table 17. Panel wiring: §2.4. (A Nokia 5110 used this bus until 2026-12-06;
its driver was removed and is in git history.)

| Signal | STM32 | Nucleo pin |
|--------|-------|------------|
| SPI clock | PA5 (D13), SPI1_SCK AF5 | CN7 pin 10 |
| SPI data (MOSI) | PB5 (D22), SPI1_MOSI AF5 | CN7 pin 13 |
| chip select, low active | PD14 (D10) | CN7 pin 16 |
| data (high) / command (low) | PD15 (D9) | CN7 pin 18 |
| reset, low active | PF12 (D8) | CN7 pin 20 |

- **MOSI on PB5 (D22), not PA7 (D11).** The Arduino MOSI pin D11 is PA7, which UM1974 Table 11
  shares with the Ethernet PHY's RMII_CRS_DV through JP6, so a jumper setting could make the PHY
  drive it. PB5 is SPI1_MOSI on another alternate function with no on-board use (D22 on the same
  connector). D11 (CN7 pin 14) stays unconnected.
- PA6 (D12, SPI1_MISO) is not used: the drivers never read the panel, and SPI1 runs one-line
  transmit-only.
- CN7 pins 13/15/17/19 also carry SPI3 (D22-D25, PB5/PB3/PA4/PB4) in the Zio pin-out. PB3 is the
  ST-LINK SWO line (SB110), unused here.
- These pins do not conflict with the pod link (CN10: PG9, PG14, PF14, PF15) or the proposed
  cable power enable (PE13).

### 2.3 Product display: options (decided 2026-12-07: A, the AITRIP ST7796S SPI module)

Requirement as of 2026-12-06: about 3.5", 480 × 320, colour, mostly text and status screens
(like the 9010A's display, with more room). 8-bit colour (256 colours, or a palette of a few
named colours) is enough. Two ways to drive it from the STM32F429:

| | A. SPI module with controller (ST7796S, ILI9488) | B. Parallel RGB panel on the F429's LTDC |
|---|---|---|
| Panel side | controller with its own frame RAM; module with 3.3 V SPI, D/C, RESET, backlight | bare RGB panel (no controller RAM), 8/16/18/24-bit parallel pixel bus with HSYNC/VSYNC/DE/PCLK |
| MCU pins | ~5 (the bench bus of §2.2), plus touch | ~20-28 (RGB data, sync, clock), plus touch |
| Frame buffer in MCU RAM | none (the controller holds the frame) | yes: 480 × 320 × 1 byte = 150 KB with LTDC's 8-bit CLUT format (L8, 256-colour palette); 300 KB at 16 bit would need external SDRAM |
| Full-screen redraw | slow: 307 KB at RGB565 over SPI; ST7796S serial write cycle about 66 ns (~15 MHz) → ~165 ms (faster if overclocked; check the datasheet of the part fitted) | effectively free: LTDC scans RAM continuously; drawing is memory writes (DMA2D can fill and blit) |
| Text-screen update | fine (only changed text is sent) | fine |
| 8-bit colour | gives no gain on the bus: ST7796S SPI takes 16-bit (RGB565) or 18-bit pixels; ILI9488 SPI takes 18-bit only (3 bytes per pixel) | the natural fit: L8 frame buffer + 256-entry palette fits in internal SRAM |
| Cost / availability | cheap (roughly US$10-20 a module with touch, not checked), very common, Arduino/ESP32 libraries | panels common too (often 40-pin FPC); more PCB work (routing, FPC connector, backlight driver) |
| Firmware | driver module over `display_bus_t` (`display.md`, "Adding a panel") | driver module that implements `display_t` as writes into the L8 buffer; board code sets up LTDC and pins |

Notes:

- Of the SPI controllers, prefer the ST7796S over the ILI9488: RGB565 over SPI is 2 bytes per
  pixel against 3.
- RAM budget for B: the F429 has 192 KB SRAM (+ 64 KB CCM, which LTDC cannot read). A 150 KB
  frame buffer leaves ~40 KB of SRAM for everything else; the console uses ~150 KB of RAM today,
  most of it the fake pod's 128 KB target memory, which a product build would leave out. A 4-bit
  (L4) or smaller window is possible if RAM gets tight.
- A third option, a controller panel on an 8080 parallel bus (FMC), is faster than SPI without a
  frame buffer in MCU RAM, but costs ~12-20 pins.
- Touch: resistive (XPT2046 on SPI) or capacitive (FT6336-class on I2C), independent of A/B.
- Leaning: A for the next bench step (cheap, reuses §2.2's wiring, needs only a driver); A or B
  for the product depending on how much of the UI redraws large areas. With mostly text, A is
  likely enough.

### 2.4 ST7796S 3.5" TFT wiring (bench)

Working 2026-12-06 with the default firmware settings (landscape, BGR, inversion off; colour bars
correct). Module: 3.5" ST7796 SPI TFT with a 9-pin header (Amazon B0HD5XT3Q2); the product module is the AITRIP 3.5" ST7796S with iron frame, same 9-pin header (pins 1-9: GND, VCC +5 V, SCL, SDA, RST, DC, CS, BL, SDA-0). Its silkscreen uses
I2C-style names for the SPI pins. Bus pins: §2.2. `make flash` builds for this panel by default.

| Module pin (silkscreen order) | Signal | STM32 | Nucleo pin |
|-------------------------------|--------|-------|------------|
| GND | ground | GND | CN7 pin 8 (or CN8 pin 11) |
| VCC | supply, **+5 V** (module has a 3.3 V LDO) | +5 V | CN8 pin 9 |
| SCL | SPI clock (SCK) | PA5 (D13, SPI1_SCK) | CN7 pin 10 |
| SDA | SPI data in (MOSI) | PB5 (D22, SPI1_MOSI) | CN7 pin 13 |
| RST | reset, low active | PF12 (D8) | CN7 pin 20 |
| DC | data (high) / command (low) | PD15 (D9) | CN7 pin 18 |
| CS | chip select, low active | PD14 (D10) | CN7 pin 16 |
| BL | backlight enable | +3.3 V | CN8 pin 7 |
| SDA-0 | SPI data out (MISO / SDO) | not connected | n/a |

```
 ST7796 3.5" module                      Nucleo-F429ZI
  GND    ------------------------------> CN7-8   GND
  VCC    ------------------------------> CN8-9   +5V
  SCL    ------------------------------> CN7-10  PA5   (SPI1_SCK)
  SDA    ------------------------------> CN7-13  PB5   (SPI1_MOSI)
  RST    ------------------------------> CN7-20  PF12
  DC     ------------------------------> CN7-18  PD15
  CS     ------------------------------> CN7-16  PD14
  BL     ------------------------------> CN8-7   +3.3V (backlight always on)
  SDA-0      (leave open)
```

- **Supply: VCC must be 5 V.** The module regulates its own 3.3 V with a 6206-series LDO (marked
  "6206A"). Fed 3.3 V, the panel rail sags and the backlight flickers; the panel did not start
  until VCC moved to +5 V. Logic stays 3.3 V (the panel runs from the LDO's 3.3 V), so the STM32
  pins drive it directly.
- **Backlight:** BL usually drives a transistor or a resistor-fed LED string, tens of mA: tie it
  to the supply, not to a GPIO, until the module's circuit is known. PWM dimming would need a
  timer pin and (probably) a transistor: later.
- **SDO / MISO** stays open: the driver never reads, and SPI1 runs transmit-only.
- **Check:** `lcd test` shows colour bars for 3 s (red, green, blue, white, black, grey, top to
  bottom); this module needs the defaults. Other modules: if red shows blue, `lcd bgr off`; if
  white shows black, `lcd invert on`; `lcd rotate 0-3` turns it; then set them in
  `ST7796_DEFAULT_CONFIG` (`st7796.h`). `lcd init <kHz>` resets and re-initialises the panel at a
  lower SPI clock, for long or poor wiring.
- **Speed:** SPI1 at 11.25 MHz (90 MHz / 8; the next step, 22.5 MHz, is above the controller's
  rated ~15 MHz); works over the bench jumper wires. Full 480 × 320 redraw (colour bars) 228 ms.
  The status screen redraws only rows that changed (~15 ms each).
- If the module also has touch (T_CLK, T_CS, T_DIN, T_DO, T_IRQ: 14-pin versions), leave those
  pins open for now.

## 3. microSD (field update)

### 3.1 Summary

| Item | Choice | Status |
|------|--------|--------|
| Interface | SDIO, 4-bit, 11.25 MHz (45 MHz / 4) | Proposed (bench check) |
| Pins | PC8-PC11 D0-D3, PC12 CK, PD2 CMD, PD3 card detect: same as the console schematic | Decided |
| Use | read `MCDEBUG.UPD` from the root of a FAT16/FAT32 card (`pod/docs/fw-update.md`) | Decided |

Firmware: `modules/sd_card` (protocol), `modules/fat_ro` (read-only FAT), `bsp/.../sdio_hw.c`
(register-level SDIO, FIFO polled with interrupts off per burst of up to 16 blocks, no DMA). The
data clock is conservative for jumper wires; the console board can try 22.5 MHz (div 0).

### 3.2 Bench wiring (Nucleo-F429ZI)

All SDIO pins are on CN8 (left Zio connector, outer row). The breakout must bring out all six
lines: SPI-only modules (CS/SCK/MOSI/MISO, often with a 5 V regulator and level shifter) do not
work.

| microSD | Signal | Nucleo pin | Connector |
|---------|--------|------------|-----------|
| CLK | SDIO_CK | PC12 (D47) | CN8 pin 10 |
| CMD | SDIO_CMD | PD2 (D48) | CN8 pin 12 |
| DAT0 | SDIO_D0 | PC8 (D43) | CN8 pin 2 |
| DAT1 | SDIO_D1 | PC9 (D44) | CN8 pin 4 |
| DAT2 | SDIO_D2 | PC10 (D45) | CN8 pin 6 |
| DAT3 / CD | SDIO_D3 | PC11 (D46) | CN8 pin 8 |
| VDD | +3.3 V | +3V3 | CN8 pin 7 |
| VSS | ground | GND | CN8 pin 11 or 13 |
| card detect (optional) | switch to GND when a card is in | PD3 (D55) | CN9 pin 10 |

- **3.3 V only.** The card's supply and signals are 3.3 V.
- **Pull-ups:** the firmware enables the STM32's internal pull-ups (~40 kΩ) on CMD, D0-D3 and
  card detect, so a bare socket works. 10-47 kΩ external pull-ups on CMD and D0-D3 (the console
  board has 47 kΩ) are better if the breakout has room. No pull-up on CLK.
- Keep the wires short (< 10 cm) and close to a ground wire.
- **Card detect** is only reported (`sd` prints it when the card does not answer); a breakout
  without the switch reads "open" and still works.
- **Check:** `sd` prints the card type, size, bus width, the FAT type and `MCDEBUG.UPD`'s size.

### 3.3 Bench only: SPI-only microSD modules

Common microSD modules bring out only CS/SCK/MOSI/MISO (SPI mode). They are **not** the console's
interface (§3.1, SDIO), but a build option lets the update be tried with one on the Nucleo:
`make flash SD_BUS=spi` (cached; `make flash SD_BUS=sdio` goes back). Firmware: `modules/sd_spi`
(SPI-mode protocol, data CRC16 checked) and `bsp/.../sd_spi_hw.c` (SPI2, polled, 5.6 MHz after
identification at 351 kHz).

| Module | Signal | Nucleo pin | Connector |
|--------|--------|------------|-----------|
| SCK | SPI2_SCK | PB13 (D18) | CN7 pin 5 |
| MOSI | SPI2_MOSI | PB15 (D17) | CN7 pin 3 |
| MISO | SPI2_MISO | PC2 (A7) | CN10 pin 9 |
| CS | GPIO | PB12 (D19) | CN7 pin 7 |
| VCC | +5 V | +5V | CN8 pin 9 |
| GND | ground | GND | CN8 pin 11 |

- **VCC 5 V** for modules with a 3.3 V regulator (AMS1117) and a 74LVC125 level shifter, which
  is most of them: on 3.3 V the regulator leaves the card at ~2.2 V. A module without either
  chip takes 3.3 V (CN8 pin 7).
- PB13 is also the Nucleo's Ethernet RMII_TXD1 (JP7 ON by default): an input on the PHY, so it
  only adds load. Remove JP7 if the clock looks bad.
- These pins do not clash with the display (SPI1, CN7 upper part), the pod link (CN10 D0-D4) or
  pod power (PE11, PE13).

## 4. Keypad

### 4.1 Matrix (console schematic, keypad sheet)

26 keys in a 5 × 6 matrix with one diode per key. Rows KP_ROW0-4 = PE2-PE6 are open-drain
outputs, driven low one at a time. Columns KP_COL0-5 = PF0-PF5 are inputs with the MCU pull-ups.
A pressed key pulls its column low through its diode. `bsp keypad_hw.c` scans the whole matrix
every millisecond (5 µs settling per row); `modules/keypad` debounces (20 ms) and reports
presses.

| | col 0 PF0 | col 1 PF1 | col 2 PF2 | col 3 PF3 | col 4 PF4 | col 5 PF5 |
|---|---|---|---|---|---|---|
| row 0 PE2 | 0 | 1 | 2 | 3 | **F1** | - |
| row 1 PE3 | 4 | 5 | 6 | 7 | **F2** | - |
| row 2 PE4 | 8 | 9 | A | B | **F3** | - |
| row 3 PE5 | C | D | E | F | **F4** | - |
| row 4 PE6 | A1 UP | A2 LEFT | A3 RIGHT | A4 DOWN | A5 ESC | ENTER |

F1-F4 are the function keys right under the display; what they do is shown in the bar along the
bottom of each screen (`display.md`). A1-A5 are the board labels of row 4 (switch values on the
keypad sheet); the firmware names them by use: the arrows sit in the column right of the hex keys,
top to bottom UP, LEFT, RIGHT, DOWN, and ESC (A5) is right of 0. ESC goes back to the menu.

### 4.2 Bench wiring (Nucleo-F429ZI)

Only F1-F4 are needed for the menu: four push buttons, each between one row pin and PF4. No
diodes are needed while only one key is pressed at a time.

| Key | Row pin | Nucleo | Column pin | Nucleo |
|-----|---------|--------|------------|--------|
| F1 | PE2 | CN9 pin 14 | PF4 | CN10 pin 11 (A8) |
| F2 | PE3 | CN9 pin 22 | PF4 | CN10 pin 11 |
| F3 | PE4 | CN9 pin 16 | PF4 | CN10 pin 11 |
| F4 | PE5 | CN9 pin 18 | PF4 | CN10 pin 11 |

The rest of the matrix: PE6 = CN9 pin 20, PF0 = CN9 pin 21, PF1 = CN9 pin 19, PF2 = CN9 pin 17,
PF3 = CN9 pin 7 (A3), PF5 = CN9 pin 9 (A4). PE2 is also on CN10 pin 25. None of these pins is used by the pod link, the
display, the microSD card or pod power (PE11, PE13). Without buttons, `key F1` on the command
line presses F1.

## 5. Bench port: WeAct RP2350B core board

Evaluation of the RP2350B as a cheaper console MCU. It passed (2026-12-21: pod link to the T20
kit, display, microSD), and the console schematic is RP2350B from rev 0.4 on, with the same pins
(`console/hw/README.md`, MCU pins). Board: WeAct Studio RP2350B core (RP2350B, 150 MHz
Cortex-M33, 520 KB SRAM, 16 MB flash, USB-C, KEY button on GP23, LED on GP25; GP0 is the optional PSRAM's chip select). Build:
`make build BOARD=weact_rp2350b` → `_build/weact_rp2350b/{console,blinky}.uf2`. Load: hold BOOT,
plug in the USB-C, copy the `.uf2` to the RP2350 drive (or `make flash BOARD=weact_rp2350b` with
an installed picotool). Pin plan: `fw/bsp/weact_rp2350b/inc/bsp_pins.h`. All I/O is 3.3 V.

What differs from the Nucleo:

- **Pod link:** a PIO UART (PIO0) at exactly 10 Mbit/s, 15 PIO clocks per bit at 150 MHz (the
  RP2350's hardware UARTs top out at clk_peri / 16 = 9.4 Mbit/s). A frame ends after 5 µs of
  line idle, checked when the pod client polls.
- **microSD:** SPI mode on SPI0 (the RP2350 has no SD bus peripheral); 7.5 MHz.
- **Console:** USB CDC serial on the board's USB-C, and UART0 (GP12/GP13, 115200 8N1) at the same
  time; either works.
- **Not yet:** console self-update (the boot ROM's A/B partitions will replace the STM32 dual
  bank; `update` still updates the pod and reports the console image as an error), and the
  hardware CRC (software CRC for now).

| Function | Signal | GPIO | Connects to |
|---|---|---|---|
| Pod link | TX, console → pod | GP2 | pod RX (dev kit: D0 = J5.8, FPGA pin 74) |
| | RX, pod → console (pull-up) | GP3 | pod TX (dev kit: D1 = J5.7, FPGA pin 75) |
| | DE, LVDS driver enable | GP4 | SN65LVDS180 DE (bench direct wiring: nothing) |
| | RE, receiver enable (low) | GP5 | SN65LVDS180 RE (bench direct wiring: nothing) |
| | ground | GND | pod GND |
| Display (ST7796S module, §2.4) | SCL, SPI1 SCK | GP10 | module SCL |
| | SDA, SPI1 TX (MOSI) | GP11 | module SDA |
| | CS (low) | GP9 | module CS |
| | DC (high = data) | GP8 | module DC |
| | RST (low) | GP14 | module RST |
| | VCC +5 V / BL / GND | 5V (VBUS) / 3V3 / GND | module VCC / BL / GND |
| | SDA-0 (MISO) | n/c | |
| microSD (SPI module, §3.3) | SCK, SPI0 | GP18 | module SCK |
| | MOSI, SPI0 TX | GP19 | module MOSI |
| | MISO, SPI0 RX (pull-up) | GP16 | module MISO |
| | CS (low) | GP17 | module CS |
| | VCC / GND | 5V (module with regulator) or 3V3 | module VCC / GND |
| Pod power (optional) | load switch EN / FLT | GP6 / GP7 | §1.8 (bench: "power on") |
| | CC1 / CC2 (ADC0 / ADC1) | GP40 / GP41 | §1.8 |
| Keypad (optional) | rows KP_ROW0-4 | GP26-GP30 | §4.1 |
| | columns KP_COL0-5 (pull-ups) | GP31-GP36 | §4.1 |
| LEDs | green / blue / red | GP25 (on board) / GP20 / GP21 | optional LED + 330 Ω to GND |
| Button | screen select (B1 on the Nucleo) | GP23 (KEY on board) | |
| Console UART | TX / RX | GP12 / GP13 | USB-serial adapter RX / TX (optional) |

Loopback test without a pod: jumper GP2 → GP3 (tests 4 and 5 fail on a loopback, as on the
Nucleo).

## References

- TI SN65LVDS180 product page and datasheet SLLS301R: https://www.ti.com/product/SN65LVDS180
- Intel MAX 10 High-Speed LVDS I/O User Guide: https://www.intel.com/content/www/us/en/docs/programmable/683760
- Intel MAX 10 10M08 Evaluation Kit: https://www.intel.com/content/www/us/en/products/details/fpga/development-kits/max/10m08-evaluation-kit.html
- STM32F429 reference manual RM0090 (USART baud rate, §30.3.4)
- ST UM1974 rev 11, STM32 Nucleo-144 boards (MB1137): Table 11 (Ethernet pins), Table 12 (solder
  bridges), Table 17
  (NUCLEO-F429ZI pin assignments): https://www.st.com/resource/en/user_manual/um1974-stm32-nucleo144-boards-mb1137-stmicroelectronics.pdf
- Sitronix ST7796S datasheet (320 × 480 TFT controller): command list §6, serial interface timing
