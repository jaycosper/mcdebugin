#include "console.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

#include "pico/stdio.h"
#include "pico/stdlib.h"

#define RX_SIZE 256u  // power of two

static uint8_t rx_buf[RX_SIZE];
static uint32_t rx_head;
static uint32_t rx_tail;

void console_init(void) { stdio_init_all(); }

// Move whatever the USB and UART stdio drivers hold into the buffer.
static void poll_input(void) {
    while (rx_head - rx_tail < RX_SIZE) {
        int c = stdio_getchar_timeout_us(0);
        if (c < 0) {
            return;
        }
        rx_buf[rx_head % RX_SIZE] = (uint8_t)c;
        rx_head++;
    }
}

void console_write(const char *s, size_t n) {
    stdio_put_string(s, (int)n, false, false);
    stdio_flush();
}

int console_getc(void) {
    poll_input();
    if (rx_tail == rx_head) {
        return -1;
    }
    uint8_t c = rx_buf[rx_tail % RX_SIZE];
    rx_tail++;
    return c;
}

bool console_abort_requested(void) {
    poll_input();
    for (uint32_t t = rx_tail; t != rx_head; t++) {
        uint8_t c = rx_buf[t % RX_SIZE];
        if (c == 0x1Bu || c == 0x03u) {
            for (uint32_t i = t; i != rx_tail; i--) {
                rx_buf[i % RX_SIZE] = rx_buf[(i - 1u) % RX_SIZE];
            }
            rx_tail++;
            return true;
        }
    }
    return false;
}

int console_printf(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) {
        console_write(buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1u);
    }
    return n;
}
