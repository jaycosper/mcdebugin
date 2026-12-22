// Bench pin plan for the WeAct Studio RP2350B core board (console/docs/hw-spec.md §5). GPIO
// numbers (GPn on the board's silkscreen). The board itself uses GP23 (KEY button), GP25 (LED)
// and GP0 (PSRAM chip select, if the PSRAM is fitted), so the plan avoids GP0 and GP24.
#ifndef BSP_PINS_H
#define BSP_PINS_H

// Console: USB-C (CDC serial) and UART0 at 115200 8N1 (e.g. the Tigard's second channel)
#define PIN_CONSOLE_TX 12  // UART0 TX (board default)
#define PIN_CONSOLE_RX 13  // UART0 RX

// Pod link: PIO0 UART at 10 Mbit/s, LVDS transceiver enables
#define PIN_POD_TX   2  // -> LVDS driver D (bench: straight to the pod's RX)
#define PIN_POD_RX   3  // <- LVDS receiver R (bench: the pod's TX), pull-up
#define PIN_POD_DE   4  // -> SN65LVDS180 DE, active high
#define PIN_POD_RE_N 5  // -> SN65LVDS180 RE, active low

// Pod power: load switch and USB-C CC (ADC: GP40-GP47 on the RP2350B)
#define PIN_POD_EN  6   // -> load switch EN, active high
#define PIN_POD_FLT 7   // <- load switch FLT, active low, pull-up
#define PIN_CC1     40  // ADC0
#define PIN_CC2     41  // ADC1

// Display: SPI1 (transmit only) plus three GPIOs
#define PIN_LCD_DC   8   // D/C, high = data
#define PIN_LCD_CS   9   // chip select, low active
#define PIN_LCD_SCK  10  // SPI1 SCK
#define PIN_LCD_MOSI 11  // SPI1 TX
#define PIN_LCD_RST  14  // reset, low active

// microSD (SPI mode): SPI0 (the board's default SPI pins)
#define PIN_SD_MISO 16  // SPI0 RX, pull-up
#define PIN_SD_CS   17  // chip select, low active (GPIO)
#define PIN_SD_SCK  18  // SPI0 SCK
#define PIN_SD_MOSI 19  // SPI0 TX

// LEDs (high = on): green on the board, blue and red optional (LED + resistor to GND)
#define PIN_LED_GREEN 25
#define PIN_LED_BLUE  20
#define PIN_LED_RED   21

// KEY button on the board (low = pressed, pull-up)
#define PIN_BUTTON 23

// Keypad: rows driven low one at a time (high-Z otherwise), columns with pull-ups
#define PIN_KP_ROW0 26  // KP_ROW0-4 = GP26-GP30
#define PIN_KP_COL0 31  // KP_COL0-5 = GP31-GP36

#endif  // BSP_PINS_H
