// Debug console: USB CDC serial on the board's USB-C and UART0 (GP12 TX, GP13 RX) at 115200 8N1,
// both at once (Pico SDK stdio). Input is buffered here (256 bytes) so Esc / Ctrl-C can be found
// without losing type-ahead. console_init() waits up to 2 s for a terminal on the USB port.
#ifndef CONSOLE_H
#define CONSOLE_H

#include <stdbool.h>
#include <stddef.h>

void console_init(void);
void console_write(const char *s, size_t n);
// Next received character, or -1 if none.
int console_getc(void);
// True if Esc or Ctrl-C has been received; that key is removed from the buffer. Other characters
// stay buffered for console_getc() (type-ahead is not lost).
bool console_abort_requested(void);
int console_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif  // CONSOLE_H
