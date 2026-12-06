// MCD_DISPLAY=pcd8544: Nokia 5110 (PCD8544, 84 x 48 mono) on the board's SPI display bus
// (bsp lcd_spi.h; wiring in docs/hw-spec.md §2.2).
#include <string.h>

#include "lcd_spi.h"
#include "pcd8544.h"
#include "screen.h"

static pcd8544_t lcd;

const char *const screen_help[] = {
    "  lcd contrast 0-7f              Nokia 5110 contrast (Vop; default 38, not saved)",
    "  lcd invert on|off              swap ink and paper",
    NULL,
};

display_t *screen_init(void) {
    lcd_spi_init(PCD8544_MAX_HZ);
    pcd8544_init(&lcd, lcd_spi_bus(), PCD8544_DEFAULT_VOP);
    return pcd8544_display(&lcd);
}

bool screen_command(cli_t *c, int argc, char **argv) {
    uint32_t v = 0;
    if (argc == 3 && strcmp(argv[1], "contrast") == 0 && cli_parse_num(argv[2], &v) && v <= 0x7Fu) {
        pcd8544_set_contrast(&lcd, (uint8_t)v);
    } else if (argc == 3 && strcmp(argv[1], "invert") == 0 &&
               (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0)) {
        pcd8544_set_inverse(&lcd, strcmp(argv[2], "on") == 0);
    } else if (argc != 1) {
        cli_printf(c, "usage: lcd [contrast 0-7f | invert on|off]\r\n");
        return false;
    }
    cli_printf(c, "lcd: Nokia 5110 (PCD8544) 84 x 48, contrast %02x, %s\r\n", lcd.vop,
               lcd.inverse ? "inverted" : "normal");
    return true;
}
