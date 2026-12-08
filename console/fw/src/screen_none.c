// MCD_DISPLAY=none: no panel. Drawing goes to an 84 x 48 framebuffer in RAM, so the application
// runs unchanged on a board without a display (and this file is the smallest example of a
// screen_<name>.c).
#include "screen.h"

static uint8_t fb[84 * 48 / 8];
static display_mono_t mono;

const char *const screen_help[] = {
    "  lcd                            no display in this build",
    NULL,
};

display_t *screen_init(void) {
    display_mono_init(&mono, fb, 84, 48, NULL, NULL);
    return &mono.display;
}

bool screen_command(cli_t *c, int argc, char **argv) {
    (void)argv;
    cli_printf(c, "lcd: no display in this build (MCD_DISPLAY=none)\r\n");
    return argc == 1;
}
