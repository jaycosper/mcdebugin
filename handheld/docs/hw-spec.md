# Handheld hardware specification

Hardware decisions for the McDebugin handheld (the link master). Product requirements are in
`../../requirements.md`; the link protocol in `../../docs/pod-link-protocol.md`. Prototype MCU
board: ST Nucleo-F429ZI (STM32F429ZI, 180 MHz).

Status of each item: **Decided**, **Proposed** (needs review or hardware check), **Open**.

## 1. Pod link physical layer

### 1.1 Summary

| Item | Value | Status |
|------|-------|--------|
| Signalling | UART 10 Mbit/s 8N1 over LVDS, 2 pairs, full duplex (`requirements.md` §6) | Decided |
| Handheld transceiver | **TI SN65LVDS180**, one per handheld (1 driver + 1 receiver) | Decided 2026-12-01 |
| Pod side | MAX 10 native LVDS I/O, no transceiver | Decided (pod design) |
| Termination | 100 Ω differential across each receiver input, at the receiver | Decided |
| Pod power | Handheld supplies +5 V on the cable through an MCU-controlled load switch; link driver on whenever the pod is powered (§1.8) | Proposed 2026-12-05 |
| Cable | 10-pin JST GH, pinout from the pod design (§1.8) | Proposed (pod design) |
| Probe-level pair | Second LVDS driver, handheld → pod (§1.7) | Open |
| Bench bring-up | EK-10M08E144 dev kit: 3.3 V UART on the Arduino header, then an SN65LVDS180 pair over Cat5e (§1.6) | Decided 2026-12-05 (pod side) |

### 1.2 The rate the handheld can actually use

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
  link's two pairs, so one chip per handheld.
- **Single 3.3 V supply**, LVTTL logic side. D, DE and RE are 5 V-tolerant (6 V absolute max),
  but are driven from 3.3 V here.
- **Enable pins (the reason to choose it over the SN65LVDS179).** DE (active high) turns the
  driver off, and RE (active low) puts R in high impedance. With R off, the STM32's pull-up on
  PG9 holds USART6 RX idle-high, so a powered-down or disabled link cannot produce framing
  garbage. With the driver off, nothing drives the cable while the pod is unplugged or the
  handheld is idle. The 179 has no enables (8 pins), which is its only difference.
- **Open-circuit fail-safe.** When A/B are open (cable unplugged), 300 kΩ pull-ups to VCC and a
  ~2.3 V detector force R high, which is UART idle. Per the datasheet, the 100 Ω termination does
  not defeat it when it sits directly across A/B. It does **not** cover a shorted pair, or a
  driven-but-idle state with VID = 0: the output is undefined there.
- **Standard LVDS levels.** VOD is 247/340/454 mV (min/typ/max) into 100 Ω, with VOC 1.2 V typ.
  The receiver accepts common mode from 0.025 V to 2.375 V with ±100 mV thresholds. This matches
  MAX 10 LVDS inputs and outputs, and tolerates about ±1 V of ground shift between handheld and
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
| Faster LVDS parts or SerDes | No benefit: the STM32 USART is the limit. A faster link needs a different handheld architecture (FPGA bridge), which `requirements.md` §6 rejected |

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
| 9, 10 | Y, Z | cable pair "handheld → pod" (Y = +) |
| 11, 12 | B, A | cable pair "pod → handheld" (A = +), 100 Ω across A–B at the pins |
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
  - The `handheld` image enables the link at boot. The console command `link [on|off]` /
    `link tx|rx on|off` switches the enables and shows their state.
  - Planned: tie the driver to pod power (§1.8): the driver is on whenever the cable +5 V is
    on, and off otherwise.
- **Polarity:** keep + to + across the cable. If a pair is swapped, the UART sees inverted data
  (a constant break). The pod FPGA could invert in logic, but the fix belongs in the wiring.
- **Pod side** (`fw/generic-pod/docs/pod-hardware.md` decision 9): the FPGA's bank 3 LVDS I/O at
  VCCIO 2.5 V, no transceivers, 100 Ω across each receive pair at the FPGA (MAX 10 has no on-chip
  LVDS termination). The pod's true-LVDS transmitter drives the SN65LVDS180 receiver directly.
  **The pod has no fail-safe bias** on its LVDS receivers. That is safe only because the pod is
  powered from the same cable: its receivers are never live while the cable is unplugged. The
  catch moves to the handheld, which must drive the "handheld → pod" pair whenever the pod is
  powered (§1.8).

### 1.6 Bench bring-up with the dev kit

The EK-10M08E144 cannot do LVDS: one 3.3 V rail feeds all its I/O banks, and MAX 10 LVDS needs
2.5 V (kit user guide 812857, Power Solution 1). So the kit's link is a **3.3 V LVTTL UART on its
Arduino header** (`docs/pod-link-protocol.md` §7 "Dev-kit wiring", pod commit 3c1ad20). Parts:
`fw/generic-pod/docs/bench-bom.md`.

| Signal | Nucleo-F429ZI | EK-10M08E144 |
|---|---|---|
| Handheld → pod | D1 = PG14, USART6_TX (CN10) | D0 = J5.8, FPGA pin 74 (pod RX, weak pull-up) |
| Pod → handheld | D0 = PG9, USART6_RX (CN10, pull-up) | D1 = J5.7, FPGA pin 75 (pod TX) |
| Ground | GND (Arduino GND pins) | GND (Arduino GND pins) |

**Step 1, direct wiring.** Male-to-male jumpers, short (≤ 20–30 cm), each next to a ground wire
(twisted pair or adjacent ribbon conductors). Optional 22–33 Ω series resistor at each TX to damp
ringing. This tests the protocol and the whole command set end to end. The handheld image needs
no change: it drives PG14/PG9 directly, and the transceiver enables on PF15/PF14 then go nowhere.
Expect all bring-up tests to pass, including 4 and 5, which fail on the PG14 → PG9 loopback.

**Step 2, LVDS.** An SN65LVDS180 on each side, wired as §1.5 on the handheld, and on the kit side
with DE tied high and RE tied low (D = kit D1, R = kit D0). 100 Ω across each receiver's A–B at the
receiver; a 1 m Cat5e cable on RJ45 breakouts, one twisted pair per direction, + to + throughout.
Also connect the two boards' grounds (a spare Cat5e pair, or the shared USB host). This tests the
handheld transceiver, its enables, the termination and the cable. The pod's native LVDS receivers
(and the fail-safe question of §1.8) can only be tested on the real pod board.

Loopback test of the STM32 alone, no kit: jumper PG14 → PG9 (README "Nucleo-F429ZI bring-up").

### 1.7 Open items

- **Probe level pair** (handheld → pod, `requirements.md` §8.1): the pod has the receiver
  (`i_probe`, bank 3, 100 Ω at the FPGA; cable pins 9/10), so the handheld needs a second LVDS
  driver. Options: an SN65LVDS1 (single driver, SOT-23-5, simplest), a second SN65LVDS180 with
  its receiver disabled, or one SN65LVDS050 for both link directions plus the probe (2 + 2,
  100 Mbit/s). Like the link driver, it must drive whenever the pod is powered, because the pod's
  probe input has no fail-safe either. Leaning SN65LVDS1; decide with the probe front end.
- **Cable** (`requirements.md` §9 item 5; pod open issue 4): conductor type (twisted-pair ribbon
  vs round shielded), 100–120 Ω pairs with termination within 10 % of the cable impedance
  (datasheet), and the handheld-end connector. The pinout is fixed by the pod (§1.8).
- **Pod power budget** (pod open issue 3): not estimated yet. It sets the load switch's current
  limit and the handheld's 5 V supply (and battery, `requirements.md` §9 item 10).
- **ESD protection** at the cable connector: the SN65LVDS180's bus pins are not rated for
  connector-level ESD. Choose a low-capacitance TVS array (open).
- **Clock accuracy:** this Nucleo's probe runs J-Link OB firmware, which provides no 8 MHz MCO,
  so SYSCLK comes from the 16 MHz HSI (factory-trimmed to about ±1 % at 25 °C, much wider over
  temperature). The 10 Mbit/s UART tolerates a few % of total error between both ends, so this is
  fine on the bench. The handheld design needs a crystal (HSE) anyway. On the Nucleo (UM1974 §HSE
  clock), HSE can come back in two ways:
  - Feed an external 8 MHz clock into PH0. The firmware's HSE-bypass mode works unchanged.
  - Fit the X3 footprint: 8 MHz, 8 pF, 20 ppm (NX3225GD-8.000M recommended), with C37/C38, SB8
    and SB9 ON, SB149 OFF. The firmware then needs HSE crystal mode (HSEBYP off), which is not
    implemented yet.
- **Pod detect:** with switched pod power (§1.8), detection is a GET_STATUS after power-up. The
  handheld keeps the driver on while the pod is powered, whether or not one answers. A load-switch
  fault (short or overcurrent on the cable) shows on FLT. No separate detect signal is needed.

### 1.8 Pod power and cable

The pod has no power of its own (`fw/generic-pod/docs/pod-hardware.md` decision 7): the handheld
supplies +5 V on the cable, and the pod regulates 3.3 V and 2.5 V from it. The pod never runs
from the target's +5 V (pod open issue 1 proposes cable-only power for v1).

**Rule: the "handheld → pod" LVDS drivers (link and probe) are on whenever the cable +5 V is
on.** The pod has no fail-safe bias, so a powered pod with an undriven input sees an undefined
level: noise on the link input decodes as garbage bytes, and on the probe input as false
signature edges.

The DE pull-down alone cannot meet this rule if the cable +5 V is always on: from reset until
`pod_uart_init()`, and during any `link off`, the pod would be powered with its input floating.
So the handheld switches the pod's power (Proposed 2026-12-05):

- **Load switch** on the cable +5 V, for example TI TPS2553 (active-high EN, resistor-set current
  limit, open-drain FLT; check its limit range and reverse-current behaviour in the datasheet
  before committing). Set the limit from the pod power
  budget (§1.7), at most 1 A (the GH contact rating). The limit also protects the handheld against
  a damaged cable or pod.
- **EN on an STM32 GPIO with a 10 kΩ pull-down**, so pod power is off from reset, like DE. The
  Nucleo pin is not chosen yet: PE13 (Zio D3, CN10, next to D2/D4) is the candidate, to be
  checked against UM1974 Table 17. FLT goes to a GPIO with the internal pull-up.
- **Order:** power on = RE on, DE on (TX idles high), then EN on; then wait for the pod's
  configuration (MAX 10 internal flash, a few ms; measure on the dev kit), then GET_STATUS. Power off
  = EN off, wait for the cable +5 V to decay, then DE off. With this order, an undriven pod input
  is never powered.
- **Firmware** (not implemented): `pod_power(on)` in the BSP, with the order above. The
  `link off` command must then also turn the pod off, or refuse while it is powered.

Cable connector (proposed by the pod design, decision 10): 10-pin JST GH, 1.25 mm, latching, 1 m.
The handheld end uses the same pinout:

| Pin | Signal | Handheld side | Pin | Signal | Handheld side |
|-----|--------|---------------|-----|--------|---------------|
| 1 | +5 V | load switch output | 6 | Link TX+ (pod → handheld) | SN65LVDS180 A (pin 12) |
| 2 | GND | | 7 | Link TX− | SN65LVDS180 B (pin 11) |
| 3 | Link RX+ (handheld → pod) | SN65LVDS180 Y (pin 9) | 8 | GND | |
| 4 | Link RX− | SN65LVDS180 Z (pin 10) | 9 | Probe+ | probe driver + |
| 5 | GND | | 10 | Probe− | probe driver − |

## 2. Display

### 2.1 Summary

| Item | Choice | Status |
|------|--------|--------|
| Product display | about 3.5" 480 × 320 colour TFT; 8-bit colour (256 colours) is enough: the UI is mostly text and status, little rich graphics. Controller and interface: §2.3 | Open (2026-12-06) |
| Bench display | Nokia 5110 module (PCD8544, 84 × 48 mono, SPI write-only, 3.3 V) | Decided, working 2026-12-06 |
| Bench TFT | 3.5" 480 × 320 ST7796S SPI module, 9-pin header (ordered 2026-12-06); same bus, §2.4 | Proposed: driver ready, not yet tried on a panel |
| Bus | SPI1 transmit-only on CN7, mode 0, 2.81 MHz (90 MHz / 32; PCD8544 max 4 MHz) | Decided |

The firmware keeps the panel behind `display_t` (`modules/display`): a driver provides
fill-rectangle, 1-bit blit and flush, and everything above (text, the status screen in
`modules/ui_status`) uses only those. The serial bus (SPI + D/C + reset) is a `display_bus_t` from
the board (`bsp/nucleo_f429zi/src/lcd_spi.c`). A TFT on the same kind of bus (ILI9488, ST7796,
ILI9341) needs only a new driver module and a `src/screen_<panel>.c`; the bus pins can stay.
Details: `display.md`.

### 2.2 Nokia 5110 wiring (Nucleo-F429ZI)

All signals are on CN7 (right-hand Zio connector, upper part), power from CN8. Pin numbers from
UM1974 Table 17.

| 5110 pin (label varies) | Signal | STM32 | Nucleo pin |
|-------------------------|--------|-------|------------|
| RST | reset, low active | PF12 (D8) | CN7 pin 20 |
| CE / SCE / CS | chip select, low active | PD14 (D10) | CN7 pin 16 |
| DC / D/C | data (high) / command (low) | PD15 (D9) | CN7 pin 18 |
| DIN / MOSI | SPI data | PB5 (D22), SPI1_MOSI AF5 | CN7 pin 13 |
| CLK / SCLK | SPI clock | PA5 (D13), SPI1_SCK AF5 | CN7 pin 10 |
| VCC | 3.3 V (**not 5 V**) | +3.3 V | CN8 pin 7 |
| BL / LIGHT / LED | backlight | see below | |
| GND | ground | GND | CN7 pin 8 (or CN8 pin 11) |

```
 Nokia 5110 module                      Nucleo-F429ZI
 +-----------------+
 | RST   ----------+--------------------> CN7-20  PF12  (D8)
 | CE    ----------+--------------------> CN7-16  PD14  (D10)
 | DC    ----------+--------------------> CN7-18  PD15  (D9)
 | DIN   ----------+--------------------> CN7-13  PB5   (D22, SPI1_MOSI)
 | CLK   ----------+--------------------> CN7-10  PA5   (D13, SPI1_SCK)
 | VCC   ----------+--------------------> CN8-7   +3.3V
 | BL    ----------+------ to 3.3 V or GND (module type, below)
 | GND   ----------+--------------------> CN7-8   GND
 +-----------------+
```

- **MOSI on PB5 (D22), not PA7 (D11).** The Arduino MOSI pin D11 is PA7, which UM1974 Table 11
  shares with the Ethernet PHY's RMII_CRS_DV through JP6, so a jumper setting could make the PHY
  drive it. PB5 is SPI1_MOSI on another alternate function with no on-board use (D22 on the same
  connector). D11 (CN7 pin 14) stays unconnected.
- PA6 (D12, SPI1_MISO) is not used: the PCD8544 has no read path, and SPI1 runs one-line
  transmit-only.
- **Backlight:** the module has its own series resistors. On the red SparkFun-style boards
  (label LED) the LEDs light with the pin at 3.3 V; on the blue boards (label BL or LIGHT) they
  light with it at GND. Try GND first (harmless on either), then 3.3 V. Not under MCU control yet.
- **Contrast:** set by Vop, which varies between modules. Default 0x38; adjust with
  `lcd contrast <hex>` (blank screen: raise it, dark screen: lower it).
- CN7 pins 13/15/17/19 also carry SPI3 (D22-D25, PB5/PB3/PA4/PB4) in the Zio pin-out. PB3 is the
  ST-LINK SWO line (SB110), unused here.
- These pins do not conflict with the pod link (CN10: PG9, PG14, PF14, PF15) or the proposed
  cable power enable (PE13).

### 2.3 Product display: options (open)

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
  frame buffer leaves ~40 KB of SRAM for everything else; the handheld uses ~150 KB of RAM today,
  most of it the fake pod's 128 KB target memory, which a product build would leave out. A 4-bit
  (L4) or smaller window is possible if RAM gets tight.
- A third option, a controller panel on an 8080 parallel bus (FMC), is faster than SPI without a
  frame buffer in MCU RAM, but costs ~12-20 pins.
- Touch: resistive (XPT2046 on SPI) or capacitive (FT6336-class on I2C), independent of A/B.
- Leaning: A for the next bench step (cheap, reuses §2.2's wiring, needs only a driver); A or B
  for the product depending on how much of the UI redraws large areas. With mostly text, A is
  likely enough.

### 2.4 ST7796S 3.5" TFT wiring (bench)

Ordered 2026-12-06: AITRIP 3.5" ST7796 SPI module with a 9-pin header (Amazon B0HBQ7NDQG). The
listing could not be read when this was written, so the pin order below is by label; check the
silkscreen. It uses the same five bus pins as the 5110 (§2.2), so connect one panel at a time and
build with `make flash DISPLAY_PANEL=st7796` (`pcd8544` to go back).

| TFT pin (usual labels) | Signal | STM32 | Nucleo pin |
|------------------------|--------|-------|------------|
| VCC | supply | +3.3 V (see below) | CN8 pin 7 |
| GND | ground | GND | CN7 pin 8 (or CN8 pin 11) |
| CS | chip select, low active | PD14 (D10) | CN7 pin 16 |
| RESET / RST | reset, low active | PF12 (D8) | CN7 pin 20 |
| DC / RS | data (high) / command (low) | PD15 (D9) | CN7 pin 18 |
| SDI / MOSI / SDA | SPI data in | PB5 (D22, SPI1_MOSI) | CN7 pin 13 |
| SCK / SCL / CLK | SPI clock | PA5 (D13, SPI1_SCK) | CN7 pin 10 |
| LED / BL | backlight | +3.3 V | CN8 pin 7 (or 5 V, below) |
| SDO / MISO | SPI data out | not connected | n/a |

```
 ST7796 3.5" module                      Nucleo-F429ZI
  VCC  --------------------------------> CN8-7   +3.3V
  GND  --------------------------------> CN7-8   GND
  CS   --------------------------------> CN7-16  PD14
  RST  --------------------------------> CN7-20  PF12
  DC   --------------------------------> CN7-18  PD15
  SDI  --------------------------------> CN7-13  PB5   (SPI1_MOSI)
  SCK  --------------------------------> CN7-10  PA5   (SPI1_SCK)
  LED  --------------------------------> CN8-7   +3.3V (backlight always on)
  SDO      (leave open)
```

- **Supply:** these modules usually take 3.3-5 V on VCC (an LDO on the back feeds the
  controller) and 3.3 V logic. 3.3 V works either way; if the module has the regulator and the
  backlight looks dim, VCC (and LED) may go to +5 V (CN8 pin 9) instead. Logic stays 3.3 V: the
  STM32 pins are not 5 V outputs. Check the module's markings before using 5 V.
- **Backlight:** LED usually drives a transistor or a resistor-fed LED string, tens of mA: tie it
  to the supply, not to a GPIO, until the module's circuit is known. PWM dimming would need a
  timer pin and (probably) a transistor: later.
- **SDO / MISO** stays open: the driver never reads, and SPI1 runs transmit-only.
- **First power-up:** the screen goes black, then shows the status screen (green title bar,
  scale 4, 480 × 320 landscape). `lcd test` shows colour bars for 3 s: if red shows blue,
  `lcd bgr off`; if white shows black (and black white), `lcd invert on`; `lcd rotate 0-3` turns
  it. Settings are not saved yet; once known, set them in `ST7796_DEFAULT_CONFIG` (`st7796.h`).
- **Speed:** SPI1 at 11.25 MHz (90 MHz / 8; the next step, 22.5 MHz, is above the controller's
  rated ~15 MHz). Measured with the driver on the Nucleo (no panel attached): a full 480 × 320
  redraw 228 ms. The status screen redraws only rows that changed (~15 ms each).
- If the module also has touch (T_CLK, T_CS, T_DIN, T_DO, T_IRQ: 14-pin versions), leave those
  pins open for now.

## References

- TI SN65LVDS180 product page and datasheet SLLS301R: https://www.ti.com/product/SN65LVDS180
- Intel MAX 10 High-Speed LVDS I/O User Guide: https://www.intel.com/content/www/us/en/docs/programmable/683760
- Intel MAX 10 10M08 Evaluation Kit: https://www.intel.com/content/www/us/en/products/details/fpga/development-kits/max/10m08-evaluation-kit.html
- STM32F429 reference manual RM0090 (USART baud rate, §30.3.4)
- ST UM1974 rev 11, STM32 Nucleo-144 boards (MB1137): Table 11 (Ethernet pins), Table 12 (solder
  bridges), Table 17
  (NUCLEO-F429ZI pin assignments): https://www.st.com/resource/en/user_manual/um1974-stm32-nucleo144-boards-mb1137-stmicroelectronics.pdf
- NXP PCD8544 datasheet (48 × 84 pixels matrix LCD controller/driver), instruction set Table 1
- Sitronix ST7796S datasheet (320 × 480 TFT controller): command list §6, serial interface timing
