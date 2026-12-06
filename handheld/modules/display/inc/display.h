// Display abstraction: what the user interface draws on, independent of the panel.
//
// A display driver fills in display_t: its size and three operations (fill a rectangle, draw a
// 1-bit bitmap in two colours, push changes to the panel). Everything above it (text, screens)
// uses only these, so a different panel (e.g. the product's 3.5" TFT) needs only a new driver.
//
// Colours are RGB565. A monochrome panel shows white (DISPLAY_WHITE) as paper and every other
// colour as ink, so a coloured bar with white text comes out as an inverted bar.
//
// display_bus_t is the usual serial bus of such panels: SPI writes with a data/command (D/C) line,
// plus a reset line and a delay. The board provides it; display drivers use it.
#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint16_t display_color_t;  // RGB565

#define DISPLAY_RGB(r, g, b) \
    ((display_color_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))
#define DISPLAY_BLACK  ((display_color_t)0x0000u)
#define DISPLAY_WHITE  ((display_color_t)0xFFFFu)
#define DISPLAY_RED    DISPLAY_RGB(0xC0, 0x00, 0x00)
#define DISPLAY_GREEN  DISPLAY_RGB(0x00, 0x90, 0x00)
#define DISPLAY_YELLOW DISPLAY_RGB(0xC0, 0x90, 0x00)
#define DISPLAY_GREY   DISPLAY_RGB(0x60, 0x60, 0x60)
#define DISPLAY_BLUE   DISPLAY_RGB(0x00, 0x40, 0xC0)
#define DISPLAY_LIGHT  DISPLAY_RGB(0xD8, 0xD8, 0xD8)

// Driver operations. The display_* functions clip, so drivers only get rectangles that lie
// completely inside the screen, with w and h >= 1.
typedef struct {
    void (*fill_rect)(void *ctx, int x, int y, int w, int h, display_color_t c);
    // w x h bitmap, rows top to bottom, (w + 7) / 8 bytes per row, MSB = leftmost pixel.
    // 1 bits are drawn in fg, 0 bits in bg.
    void (*blit_mono)(void *ctx, int x, int y, int w, int h, const uint8_t *bits,
                      display_color_t fg, display_color_t bg);
    // Send what changed since the last flush to the panel (may do nothing).
    void (*flush)(void *ctx);
} display_ops_t;

typedef struct {
    const display_ops_t *ops;
    void *ctx;
    int width;
    int height;
} display_t;

// Serial panel bus (SPI, D/C, reset). Chip select is framed by write().
typedef struct {
    void *ctx;
    // Send n bytes with D/C high (data) or low (command); returns when the last bit is out.
    void (*write)(void *ctx, bool data, const uint8_t *bytes, size_t n);
    void (*reset)(void *ctx, bool active);
    void (*delay_us)(void *ctx, uint32_t us);
} display_bus_t;

// ---- Drawing --------------------------------------------------------------------------------

// Built-in font: 5x7 glyphs (ASCII 0x20-0x7E, others drawn as '?') in 6x8 cells, scaled by an
// integer factor.
#define DISPLAY_FONT_W    6
#define DISPLAY_FONT_H    8
#define DISPLAY_MAX_SCALE 4
// Extra glyph: an up-down arrow (a toggling signal), in place of ASCII DEL.
#define DISPLAY_CHAR_UPDOWN '\x7f'
#define DISPLAY_STR_UPDOWN  "\x7f"

void display_fill_rect(display_t *d, int x, int y, int w, int h, display_color_t c);
void display_clear(display_t *d, display_color_t c);
// Text at pixel (x, y), top left of the first cell. Characters that do not fit completely are
// not drawn. scale 1..DISPLAY_MAX_SCALE. Returns the number of characters drawn.
int display_text(display_t *d, int x, int y, const char *s, display_color_t fg, display_color_t bg,
                 int scale);
// Text rotated 90 degrees counter-clockwise, reading bottom to top: (x, y) is the bottom left
// corner of the first character; each cell is 8 * scale wide, 6 * scale high (the tops of the
// letters face left). Stops at the top edge. Returns the number of characters drawn.
int display_text_up(display_t *d, int x, int y, const char *s, display_color_t fg,
                    display_color_t bg, int scale);
// Rectangle outline, line width t, inside (x, y, w, h).
void display_rect(display_t *d, int x, int y, int w, int h, int t, display_color_t c);
void display_flush(display_t *d);

// ---- 1-bit framebuffer ------------------------------------------------------------------------

// A display_t over a 1-bit framebuffer in page layout: byte [(y / 8) * width + x], bit y % 8
// (LSB at the top), 1 = ink. This is the RAM layout of PCD8544 (Nokia 5110), SSD1306 and ST7565
// controllers, whose drivers send the buffer as is. flush() calls the given function if
// anything was drawn since the last flush.
typedef struct display_mono display_mono_t;
typedef void (*display_mono_flush_fn)(void *ctx, const display_mono_t *m);

struct display_mono {
    display_t display;
    uint8_t *buf;  // width * ((height + 7) / 8) bytes
    size_t size;
    bool dirty;
    display_mono_flush_fn flush;  // may be NULL
    void *flush_ctx;
};

void display_mono_init(display_mono_t *m, uint8_t *buf, int width, int height,
                       display_mono_flush_fn flush, void *flush_ctx);
bool display_mono_pixel(const display_mono_t *m, int x, int y);  // true = ink

// ---- 16-bit framebuffer -----------------------------------------------------------------------

// A display_t over an RGB565 framebuffer in RAM, pixel (x, y) at buf[y * width + x]. Used on the
// host to preview colour screens (make sim: "lcd ppm") and in tests; flush does nothing.
typedef struct {
    display_t display;
    uint16_t *buf;  // width * height
} display_fb16_t;

void display_fb16_init(display_fb16_t *f, uint16_t *buf, int width, int height);
static inline display_color_t display_fb16_pixel(const display_fb16_t *f, int x, int y) {
    return f->buf[y * f->display.width + x];
}

#endif  // DISPLAY_H
