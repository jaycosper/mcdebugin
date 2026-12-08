// The handheld's display, as the application sees it. This is the only interface main.c uses;
// which panel is fitted is chosen at build time (MCD_DISPLAY in src/app.cmake), and each choice
// is one src/screen_<name>.c that implements these three functions. console/docs/display.md has the
// layering and how to add a panel.
#ifndef SCREEN_H
#define SCREEN_H

#include <stdbool.h>

#include "cli.h"
#include "display.h"

// Bring up the bus and the panel; returns the display to draw on (never NULL).
display_t *screen_init(void);

// Panel-specific settings for the "lcd" command (argv[0] is "lcd"). With no arguments, print the
// panel name and settings. Returns false on a usage error (after printing the usage).
bool screen_command(cli_t *c, int argc, char **argv);

// Help lines for "lcd help", each "  lcd ...   description" (no line ending), NULL-terminated.
extern const char *const screen_help[];

#endif  // SCREEN_H
