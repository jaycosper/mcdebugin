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
| Bench bring-up | Direct 3.3 V LVTTL wiring, short wires, no transceivers (§1.6) | Proposed |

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
| 3 | RE (active low) | STM32 GPIO, "LINK_RX_EN_N" (pin TBD); bench: tie to GND |
| 4 | DE | STM32 GPIO, "LINK_TX_EN" (pin TBD); bench: tie to 3.3 V |
| 5 | D | PG14, USART6_TX |
| 6, 7 | GND | GND |
| 9, 10 | Y, Z | cable pair "handheld → pod" (Y = +) |
| 11, 12 | B, A | cable pair "pod → handheld" (A = +), 100 Ω across A–B at the pins |
| 13, 14 | VCC | 3.3 V; 0.1 µF at the pins (plus 1 µF nearby) |

- **Enable pins:** pick two free GPIOs when the handheld schematic is drawn. Check them against
  the Nucleo-144 user manual (UM1974), because several port-G pins go to the Ethernet PHY. Until
  then, tie DE high and RE low. The firmware does not drive the enables yet.
- **Polarity:** keep + to + across the cable. If a pair is swapped, the UART sees inverted data
  (a constant break). The pod FPGA could invert in logic, but the fix belongs in the wiring.
- **Pod side:** 100 Ω across the FPGA's LVDS input pair (unless on-chip termination is used),
  close to the FPGA. The MAX 10 LVDS receiver has no fail-safe, so the pod needs external bias
  resistors to hold an unplugged input at a defined "1". This is the pod's open item
  (`requirements.md` §9 item 1).

### 1.6 Bench bring-up without transceivers

To test the protocol before the transceivers are fitted, wire the STM32 straight to the FPGA dev
kit with 3.3 V single-ended signals:

- PG14 (TX) → pod RX pin, pod TX pin → PG9 (RX), plus GND. Keep each signal next to its own ground
  wire (twisted pair or adjacent ribbon conductors), under ~20–30 cm.
- Optional 22–33 Ω series resistor at each driving end, to damp ringing.
- The pod's two link pins must be assigned 3.3-V LVTTL in the Quartus project, in a 3.3 V bank.
  That change is the pod side's to make (`fw/generic-pod/prj/top.tcl`).
- Loopback test of the STM32 alone: jumper PG14 → PG9 (README "Running on the board").

### 1.7 Open items

- **Dev-kit LVDS:** MAX 10 true LVDS needs its bank's VCCIO at 2.5 V (Intel MAX 10 LVDS user
  guide; 3.3 V is unsupported and can damage the device). Confirm on the EK-10M08E144 schematic
  which banks are 2.5 V before using the current LVDS pin locations (PIN_58/60). Intel's kit page
  mentions an adjustable VCCIO only for bank 8. (Pod side.)
- **Probe level pair** (handheld → pod, `requirements.md` §8.1): a second driver is needed. Either
  a second SN65LVDS180 with its receiver disabled, or an SN65LVDS1, or move both directions plus
  the probe into an SN65LVDS050 (2 + 2, 100 Mbit/s).
- **Cable and connector** (`requirements.md` §9 item 5): 100–120 Ω twisted pairs, termination
  within 10 % of the cable impedance (datasheet).
- **ESD protection** at the cable connector: the SN65LVDS180's bus pins are not rated for
  connector-level ESD. Choose a low-capacitance TVS array (open).
- **Enable GPIO assignment** and firmware control (power-up order: R enabled after the USART is
  configured; driver enabled when a pod is detected).

## References

- TI SN65LVDS180 product page and datasheet SLLS301R: https://www.ti.com/product/SN65LVDS180
- Intel MAX 10 High-Speed LVDS I/O User Guide: https://www.intel.com/content/www/us/en/docs/programmable/683760
- Intel MAX 10 10M08 Evaluation Kit: https://www.intel.com/content/www/us/en/products/details/fpga/development-kits/max/10m08-evaluation-kit.html
- STM32F429 reference manual RM0090 (USART baud rate, §30.3.4); Nucleo-144 user manual UM1974
