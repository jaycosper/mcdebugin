// ST7796S driver: 3.5" 320 x 480 colour TFT modules on 4-wire SPI (CS, D/C, SCK, MOSI, RESET).
//
// Direct drawing: each display_t operation sets a window in the controller's frame RAM and
// streams RGB565 pixels into it; flush does nothing. Nothing is buffered in the MCU.
//
// Modules differ in panel wiring, so three settings can be changed at any time:
//   rotation 0-3  0 = portrait 320 x 480 (header at the top), 1 = landscape 480 x 320, 2, 3 = 180°
//   bgr           panel colour order: if red shows as blue, flip it
//   invert        colour inversion (INVON): IPS panels usually need it; if white shows as black,
//                 flip it
// SPI: mode 0, serial write cycle >= 66 ns in the datasheet (~15 MHz); writes only, MISO unused.
#ifndef ST7796_H
#define ST7796_H

#include "display.h"

#define ST7796_NATIVE_W 320
#define ST7796_NATIVE_H 480
#define ST7796_MAX_HZ   15000000u

typedef struct {
    uint8_t rotation;  // 0-3
    bool bgr;
    bool invert;
} st7796_config_t;

// Landscape, BGR order, no inversion: the usual settings of these modules.
#define ST7796_DEFAULT_CONFIG ((st7796_config_t){.rotation = 1, .bgr = true, .invert = false})

typedef struct {
    const display_bus_t *bus;
    display_t display;
    st7796_config_t cfg;
} st7796_t;

// Hardware and software reset, sleep out, RGB565, orientation, display on, screen cleared to
// black. Takes ~0.5 s (the controller needs 120 ms after each reset and after sleep out).
void st7796_init(st7796_t *p, const display_bus_t *bus, const st7796_config_t *cfg);
display_t *st7796_display(st7796_t *p);
// Each takes effect at once; rotation also changes display.width/height. Content already on the
// glass is not redrawn.
void st7796_set_rotation(st7796_t *p, uint8_t rotation);
void st7796_set_bgr(st7796_t *p, bool bgr);
void st7796_set_invert(st7796_t *p, bool invert);

#endif  // ST7796_H
