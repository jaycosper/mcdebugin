# Handheld board (KiCad 10)

Schematic of the McDebugin handheld without the Nucleo. Revision 0.1 is a draft started
2026-12-06; there is no PCB layout yet. The firmware is in `../../handheld/`, and the hardware
decisions are in `../../handheld/docs/hw-spec.md`. The pod board will go in `../z80-pod/`.

Open `handheld.kicad_pro` in KiCad 10. `kicad-cli` and KiCad's Python are inside the AppImage:

```sh
K=/mnt/shared-data/linux-programs/kicad/kicad-10.0.7-x86_64.AppImage
$K kicad-cli sch erc --severity-all handheld.kicad_sch     # 0 violations at rev 0.1
$K kicad-cli sch export pdf -o handheld.pdf handheld.kicad_sch
$K kicad-cli sch export bom -o bom.csv --group-by Value,Footprint handheld.kicad_sch
```

## Sheets

| Sheet | Contents |
|-------|----------|
| Power | 5 V DC jack, power switch, 2 A polyfuse, reverse-polarity P-FET, 5 V TVS, AP2112K-3.3, power LED |
| MCU | STM32F429ZIT6 (LQFP-144, the Nucleo-F429ZI's part), decoupling, 8 MHz crystal, reset, BOOT0, SWD (10-pin 1.27 mm), console UART header, user button, 3 LEDs |
| Pod link | USB-C receptacle, SN65LVDS180 (link), SN65LVDS047 (probe level, 2 of 4 drivers), TPS2553 cable +5 V switch, CC Rp, 3 × TPD4E05U06 ESD |
| UI | ST7796 TFT module header, microSD (SDIO), 5 × 5 keypad header, probe front-end header |

The sheets are netlist-style. Every pin has a short wire to a net label, a power symbol or a
no-connect flag, and nets that cross sheets use global labels. The connectivity is complete and
ERC-checked, but the parts are not yet arranged to show signal flow. Tidy them in the editor.

## MCU pins

The pin map keeps the Nucleo bench pins (`hw-spec.md` §1.5, §1.8, §2.2), so
`handheld/bsp/nucleo_f429zi` carries over.

| Function | Pins |
|----------|------|
| Pod link: USART6 TX / RX, DE, RE_N | PG14 / PG9, PF15, PF14 |
| Pod power: load switch EN, FLT_N; CC1 / CC2 (ADC1_IN3 / IN10) | PE13, PE11; PA3 / PC0 |
| Display: SPI1 SCK / MOSI, CS_N, DC, RST_N | PA5 / PB5, PD14, PD15, PF12 |
| Console: USART3 TX / RX | PD8 / PD9 |
| LEDs green / blue / red; user button (active high) | PB0 / PB7 / PB14; PC13 |
| SWD: SWDIO, SWCLK, SWO, NRST | PA13, PA14, PB3 |
| HSE 8 MHz crystal | PH0 / PH1 |
| **New:** microSD SDIO D0-D3, CLK, CMD; card detect | PC8-PC11, PC12, PD2; PD3 |
| **New:** keypad rows 0-4 (outputs), columns 0-4 (inputs, pull-ups) | PE2-PE6, PF0-PF4 |
| **New:** probe level (TIM5_CH1, logic-probe counting) | PA0 |

The other I/O pins have no-connect flags and are free.

## Design decisions in this draft (proposed)

- **USB-C pod cable** (`hw-spec.md` §1.8, `fw/generic-pod/docs/bench-bom.md` §B2):
  - Handheld → pod link on D+/D− (both rows).
  - Pod → handheld on RX1, with 100 Ω across it. RX2 is also terminated with 100 Ω.
  - Probe level on TX1 and TX2. Both are driven, so the plug works either way round.
  - VBUS comes from the load switch. SBU is not connected.
- **Probe drivers: SN65LVDS047** (quad LVDS driver, TSSOP-16; 2 of its 4 drivers used). It
  replaces the SN65LVDS1 that hw-spec §1.7 leaned towards.
  - Its enable is EN high AND EN_N low or open (SLLS416 truth table). EN is tied to LINK_DE and
    EN_N to GND.
  - So the probe drivers follow the link driver, and the firmware's power order (DE on, then the
    load switch; load switch off, then DE off) keeps every handheld → pod pair driven while the pod
    is powered.
  - When DE is low, the outputs are high-impedance. That avoids back-powering an unpowered pod; the
    SN65LVDS1 has no enable.
- **TPS2553 load switch** (SLVS841G):
  - Pin 1 IN, 2 GND, 3 EN (active high), 4 FAULT_N, 5 ILIM, 6 OUT.
  - R_ILIM is 24.9 kΩ, which gives 1.0 A typical (IOS = 23950 / (R − 0.977), in mA and kΩ). Set
    it from the pod power budget, which is still open.
  - It blocks reverse current (IREV 1 µA max).
  - It has no output discharge, so a 10 kΩ resistor bleeds VBUS when the switch is off.
  - EN has a 10 kΩ pull-down (pod off from reset); FAULT_N has a 10 kΩ pull-up.
- **CC:** 56 kΩ Rp to 3.3 V on each CC pin, read by the ADC. The thresholds are in
  `modules/pod_power`.
- **ESD:** TPD4E05U06 (0.5 pF) on all 10 high-speed lines and on CC1 and CC2. VBUS has no TVS
  yet.
- **Power input:** 5 V DC (requirements: < 10 W DC input, power switch, indicator; battery
  optional). The 3.3 V rail comes from an AP2112K-3.3 (600 mA).
- **Display:** the bench ST7796 module's 9-pin header (`hw-spec.md` §2.4), with VCC from 5 V and
  BL on 3.3 V. The product display is still open (§2.3).
- **Clock:** an 8 MHz crystal (NX3225GD, CL 8 pF, 10 pF load capacitors). The firmware still runs
  from HSI and needs HSE crystal mode added.

## To check before layout

- **USB-C footprint:** confirm that the Amphenol 12401610E4-2A is a full 24-pin receptacle and
  that its pad names match the symbol (A1-A12, B1-B12, SH).
- **microSD:** confirm that the Hirose DM3AT footprint's pad numbers match `Micro_SD_Card_Det1`,
  and which way the detect switch works.
- **SN65LVDS180** (project symbol `lib/mcdebugin.kicad_sym`): its pinout comes from the hw-spec
  table and the datasheet. Check it again against SLLS301R.
- **Budgets:** the 3.3 V current (microSD write peaks) and the 5 V input (pod, display backlight).
- **MCU:** the final part. The pin map only uses features that the F42x/F43x parts share.
- **Probe:** the probe front end (thresholds, BNC, protection) is not designed. J8 only carries
  the logic level.

## Files

- `handheld.kicad_pro`, `handheld.kicad_sch` (root), `power`, `mcu`, `pod_link`, `ui` sheets.
- `lib/mcdebugin.kicad_sym`: project symbols that are not in KiCad's libraries (SN65LVDS180D,
  TPS2553DBV). `sym-lib-table` points at it.
- `tools/`: the bootstrap generator that wrote revision 0.1:
  - `gen_schematic.py`: the netlist as Python. It embeds symbols from KiCad's libraries.
  - `make_lib.py`: the project symbols.
  - `kisexpr.py`: the s-expression reader and writer.

  The generator is a record of how this revision was made. **Do not rerun it** once the schematic
  has been edited in KiCad: it rewrites the sheets and discards the edits.
