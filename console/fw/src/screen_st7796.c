// MCD_DISPLAY=st7796: 3.5" 480 x 320 ST7796S TFT module on the board's SPI display bus
// (bsp lcd_spi.h; wiring in console/docs/hw-spec.md §2.4). SPI at 11.25 MHz (90 MHz / 8, the
// fastest step under the controller's ~15 MHz).
#include <stdlib.h>
#include <string.h>

#include "bsp.h"
#include "lcd_spi.h"
#include "screen.h"
#include "st7796.h"

#define TEST_HOLD_US 3000000u

static st7796_t tft;
static uint32_t spi_hz;

const char *const screen_help[] = {
    "  lcd rotate 0-3                 0 portrait, 1 landscape (default), 2/3 turned 180 deg",
    "  lcd bgr on|off                 colour order: flip if red shows as blue",
    "  lcd invert on|off              colour inversion: flip if white shows as black",
    "  lcd test                       colour bars for 3 s (red green blue white black grey)",
    "  lcd init <kHz>                 reset + re-init the panel, SPI at most <kHz> (decimal)",
    NULL,
};

display_t *screen_init(void) {
    spi_hz = lcd_spi_init(ST7796_MAX_HZ);
    st7796_init(&tft, lcd_spi_bus(), &ST7796_DEFAULT_CONFIG);
    return st7796_display(&tft);
}

static bool on_off(const char *s, bool *v) {
    if (strcmp(s, "on") == 0 || strcmp(s, "off") == 0) {
        *v = s[1] == 'n';
        return true;
    }
    return false;
}

// Red, green, blue, white, black, grey bars, with labels: red must show red (else "lcd bgr"),
// white must show white (else "lcd invert").
static void colour_bars(cli_t *c) {
    static const struct {
        display_color_t colour;
        const char *name;
    } kBars[] = {{DISPLAY_RGB(0xFF, 0, 0), "red"},  {DISPLAY_RGB(0, 0xFF, 0), "green"},
                 {DISPLAY_RGB(0, 0, 0xFF), "blue"}, {DISPLAY_WHITE, "white"},
                 {DISPLAY_BLACK, "black"},          {DISPLAY_GREY, "grey"}};
    display_t *d = &tft.display;
    const int n = (int)(sizeof kBars / sizeof kBars[0]);
    const uint32_t t0 = bsp_now_us();
    for (int i = 0; i < n; i++) {
        int y0 = d->height * i / n;
        int y1 = d->height * (i + 1) / n;
        display_fill_rect(d, 0, y0, d->width, y1 - y0, kBars[i].colour);
        display_color_t fg = kBars[i].colour == DISPLAY_BLACK ? DISPLAY_WHITE : DISPLAY_BLACK;
        display_text(d, 8, y0 + 4, kBars[i].name, fg, kBars[i].colour, 2);
    }
    cli_printf(c, "colour bars, top to bottom: red green blue white black grey (%lu ms)\r\n",
               (unsigned long)((bsp_now_us() - t0) / 1000u));
    bsp_delay_us(TEST_HOLD_US);
}

// decimal kHz (cli_parse_num reads hex), 100 .. controller maximum
static bool parse_khz(const char *s, uint32_t *khz) {
    char *end = NULL;
    unsigned long v = strtoul(s, &end, 10);
    if (end == s || *end != '\0' || v < 100u || v > ST7796_MAX_HZ / 1000u) {
        return false;
    }
    *khz = (uint32_t)v;
    return true;
}

bool screen_command(cli_t *c, int argc, char **argv) {
    uint32_t v = 0;
    bool b = false;
    if (argc == 3 && strcmp(argv[1], "rotate") == 0 && cli_parse_num(argv[2], &v) && v <= 3u) {
        st7796_set_rotation(&tft, (uint8_t)v);
    } else if (argc == 3 && strcmp(argv[1], "bgr") == 0 && on_off(argv[2], &b)) {
        st7796_set_bgr(&tft, b);
    } else if (argc == 3 && strcmp(argv[1], "invert") == 0 && on_off(argv[2], &b)) {
        st7796_set_invert(&tft, b);
    } else if (argc == 2 && strcmp(argv[1], "test") == 0) {
        colour_bars(c);
    } else if (argc == 3 && strcmp(argv[1], "init") == 0 && parse_khz(argv[2], &v)) {
        // bring-up aid: slower SPI for long jumper wires; keeps rotation/bgr/invert
        st7796_config_t cfg = tft.cfg;
        spi_hz = lcd_spi_init(v * 1000u);
        st7796_init(&tft, lcd_spi_bus(), &cfg);
    } else if (argc != 1) {
        cli_printf(c,
                   "usage: lcd [rotate 0-3 | bgr on|off | invert on|off | test | init <kHz>]\r\n");
        return false;
    }
    cli_printf(c, "lcd: ST7796S %d x %d, rotation %u, %s, inversion %s, SPI %lu.%02lu MHz\r\n",
               tft.display.width, tft.display.height, tft.cfg.rotation, tft.cfg.bgr ? "BGR" : "RGB",
               tft.cfg.invert ? "on" : "off", (unsigned long)(spi_hz / 1000000u),
               (unsigned long)(spi_hz % 1000000u / 10000u));
    return true;
}
