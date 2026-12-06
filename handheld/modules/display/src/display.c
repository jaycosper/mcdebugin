#include "display.h"

#include <string.h>

// 5x7 font, ASCII 0x20-0x7E: five columns per glyph, LSB = top row.
static const uint8_t kFont[95][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5F, 0x00, 0x00},  // ' ' !
    {0x00, 0x07, 0x00, 0x07, 0x00}, {0x14, 0x7F, 0x14, 0x7F, 0x14},  // " #
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62},  // $ %
    {0x36, 0x49, 0x55, 0x22, 0x50}, {0x00, 0x05, 0x03, 0x00, 0x00},  // & '
    {0x00, 0x1C, 0x22, 0x41, 0x00}, {0x00, 0x41, 0x22, 0x1C, 0x00},  // ( )
    {0x14, 0x08, 0x3E, 0x08, 0x14}, {0x08, 0x08, 0x3E, 0x08, 0x08},  // * +
    {0x00, 0x50, 0x30, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08},  // , -
    {0x00, 0x60, 0x60, 0x00, 0x00}, {0x20, 0x10, 0x08, 0x04, 0x02},  // . /
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00},  // 0 1
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31},  // 2 3
    {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39},  // 4 5
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},  // 6 7
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E},  // 8 9
    {0x00, 0x36, 0x36, 0x00, 0x00}, {0x00, 0x56, 0x36, 0x00, 0x00},  // : ;
    {0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14},  // < =
    {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06},  // > ?
    {0x32, 0x49, 0x79, 0x41, 0x3E}, {0x7E, 0x11, 0x11, 0x11, 0x7E},  // @ A
    {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22},  // B C
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, {0x7F, 0x49, 0x49, 0x49, 0x41},  // D E
    {0x7F, 0x09, 0x09, 0x09, 0x01}, {0x3E, 0x41, 0x49, 0x49, 0x7A},  // F G
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00},  // H I
    {0x20, 0x40, 0x41, 0x3F, 0x01}, {0x7F, 0x08, 0x14, 0x22, 0x41},  // J K
    {0x7F, 0x40, 0x40, 0x40, 0x40}, {0x7F, 0x02, 0x0C, 0x02, 0x7F},  // L M
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E},  // N O
    {0x7F, 0x09, 0x09, 0x09, 0x06}, {0x3E, 0x41, 0x51, 0x21, 0x5E},  // P Q
    {0x7F, 0x09, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31},  // R S
    {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F},  // T U
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F},  // V W
    {0x63, 0x14, 0x08, 0x14, 0x63}, {0x07, 0x08, 0x70, 0x08, 0x07},  // X Y
    {0x61, 0x51, 0x49, 0x45, 0x43}, {0x00, 0x7F, 0x41, 0x41, 0x00},  // Z [
    {0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x7F, 0x00},  // \ ]
    {0x04, 0x02, 0x01, 0x02, 0x04}, {0x40, 0x40, 0x40, 0x40, 0x40},  // ^ _
    {0x00, 0x01, 0x02, 0x04, 0x00}, {0x20, 0x54, 0x54, 0x54, 0x78},  // ` a
    {0x7F, 0x48, 0x44, 0x44, 0x38}, {0x38, 0x44, 0x44, 0x44, 0x20},  // b c
    {0x38, 0x44, 0x44, 0x48, 0x7F}, {0x38, 0x54, 0x54, 0x54, 0x18},  // d e
    {0x08, 0x7E, 0x09, 0x01, 0x02}, {0x0C, 0x52, 0x52, 0x52, 0x3E},  // f g
    {0x7F, 0x08, 0x04, 0x04, 0x78}, {0x00, 0x44, 0x7D, 0x40, 0x00},  // h i
    {0x20, 0x40, 0x44, 0x3D, 0x00}, {0x7F, 0x10, 0x28, 0x44, 0x00},  // j k
    {0x00, 0x41, 0x7F, 0x40, 0x00}, {0x7C, 0x04, 0x18, 0x04, 0x78},  // l m
    {0x7C, 0x08, 0x04, 0x04, 0x78}, {0x38, 0x44, 0x44, 0x44, 0x38},  // n o
    {0x7C, 0x14, 0x14, 0x14, 0x08}, {0x08, 0x14, 0x14, 0x18, 0x7C},  // p q
    {0x7C, 0x08, 0x04, 0x04, 0x08}, {0x48, 0x54, 0x54, 0x54, 0x20},  // r s
    {0x04, 0x3F, 0x44, 0x40, 0x20}, {0x3C, 0x40, 0x40, 0x20, 0x7C},  // t u
    {0x1C, 0x20, 0x40, 0x20, 0x1C}, {0x3C, 0x40, 0x30, 0x40, 0x3C},  // v w
    {0x44, 0x28, 0x10, 0x28, 0x44}, {0x0C, 0x50, 0x50, 0x50, 0x3C},  // x y
    {0x44, 0x64, 0x54, 0x4C, 0x44}, {0x00, 0x08, 0x36, 0x41, 0x00},  // z {
    {0x00, 0x00, 0x7F, 0x00, 0x00}, {0x00, 0x41, 0x36, 0x08, 0x00},  // | }
    {0x08, 0x04, 0x08, 0x10, 0x08},                                  // ~
};

static const uint8_t kUpDown[5] = {0x14, 0x22, 0x7F, 0x22, 0x14};  // DISPLAY_CHAR_UPDOWN

static const uint8_t *glyph(unsigned char c) {
    if (c == (unsigned char)DISPLAY_CHAR_UPDOWN) {
        return kUpDown;
    }
    return kFont[(c >= 0x20u && c <= 0x7Eu ? c : (unsigned)'?') - 0x20u];
}

static int clamp_scale(int scale) {
    return scale < 1 ? 1 : (scale > DISPLAY_MAX_SCALE ? DISPLAY_MAX_SCALE : scale);
}

// Is pixel (px, py) of a scaled 6 x 8 character cell ink?
static bool cell_ink(const uint8_t *g, int px, int py, int scale) {
    int col = px / scale;
    return col < 5 && ((g[col] >> (py / scale)) & 1u);
}

#define CELL_BYTES \
    (DISPLAY_FONT_H * DISPLAY_MAX_SCALE * ((DISPLAY_FONT_H * DISPLAY_MAX_SCALE + 7) / 8))

void display_fill_rect(display_t *d, int x, int y, int w, int h, display_color_t c) {
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > d->width) {
        w = d->width - x;
    }
    if (y + h > d->height) {
        h = d->height - y;
    }
    if (w > 0 && h > 0) {
        d->ops->fill_rect(d->ctx, x, y, w, h, c);
    }
}

void display_clear(display_t *d, display_color_t c) {
    display_fill_rect(d, 0, 0, d->width, d->height, c);
}

int display_text(display_t *d, int x, int y, const char *s, display_color_t fg, display_color_t bg,
                 int scale) {
    scale = clamp_scale(scale);
    const int cw = DISPLAY_FONT_W * scale;
    const int ch = DISPLAY_FONT_H * scale;
    const int stride = (cw + 7) / 8;
    if (x < 0 || y < 0 || y + ch > d->height) {
        return 0;
    }
    uint8_t bits[CELL_BYTES];
    int n = 0;
    for (; s[n] != '\0' && x + cw <= d->width; n++, x += cw) {
        const uint8_t *g = glyph((unsigned char)s[n]);
        memset(bits, 0, sizeof bits);
        for (int py = 0; py < ch; py++) {
            for (int px = 0; px < cw; px++) {
                if (cell_ink(g, px, py, scale)) {
                    bits[py * stride + px / 8] |= (uint8_t)(0x80u >> (px % 8));
                }
            }
        }
        d->ops->blit_mono(d->ctx, x, y, cw, ch, bits, fg, bg);
    }
    return n;
}

int display_text_up(display_t *d, int x, int y, const char *s, display_color_t fg,
                    display_color_t bg, int scale) {
    scale = clamp_scale(scale);
    const int cw = DISPLAY_FONT_H * scale;  // rotated cell: 8 wide, 6 high
    const int ch = DISPLAY_FONT_W * scale;
    const int stride = (cw + 7) / 8;
    if (x < 0 || x + cw > d->width || y > d->height) {
        return 0;
    }
    uint8_t bits[CELL_BYTES];
    int n = 0;
    for (; s[n] != '\0' && y - ch >= 0; n++, y -= ch) {
        const uint8_t *g = glyph((unsigned char)s[n]);
        memset(bits, 0, sizeof bits);
        // rotated 90 degrees counter-clockwise: glyph pixel (gx, gy) -> cell (gy, 6 * scale - 1 -
        // gx)
        for (int ry = 0; ry < ch; ry++) {
            for (int rx = 0; rx < cw; rx++) {
                if (cell_ink(g, ch - 1 - ry, rx, scale)) {
                    bits[ry * stride + rx / 8] |= (uint8_t)(0x80u >> (rx % 8));
                }
            }
        }
        d->ops->blit_mono(d->ctx, x, y - ch, cw, ch, bits, fg, bg);
    }
    return n;
}

void display_rect(display_t *d, int x, int y, int w, int h, int t, display_color_t c) {
    display_fill_rect(d, x, y, w, t, c);
    display_fill_rect(d, x, y + h - t, w, t, c);
    display_fill_rect(d, x, y + t, t, h - 2 * t, c);
    display_fill_rect(d, x + w - t, y + t, t, h - 2 * t, c);
}

void display_flush(display_t *d) { d->ops->flush(d->ctx); }

// ---- 1-bit framebuffer ------------------------------------------------------------------------

static bool is_ink(display_color_t c) { return c != DISPLAY_WHITE; }

static void mono_set(display_mono_t *m, int x, int y, bool ink) {
    uint8_t *b = &m->buf[(size_t)(y / 8) * (size_t)m->display.width + (size_t)x];
    uint8_t bit = (uint8_t)(1u << (y % 8));
    *b = ink ? (uint8_t)(*b | bit) : (uint8_t)(*b & ~bit);
}

static void mono_fill(void *ctx, int x, int y, int w, int h, display_color_t c) {
    display_mono_t *m = ctx;
    bool ink = is_ink(c);
    for (int py = y; py < y + h; py++) {
        for (int px = x; px < x + w; px++) {
            mono_set(m, px, py, ink);
        }
    }
    m->dirty = true;
}

static void mono_blit(void *ctx, int x, int y, int w, int h, const uint8_t *bits,
                      display_color_t fg, display_color_t bg) {
    display_mono_t *m = ctx;
    const int stride = (w + 7) / 8;
    bool fg_ink = is_ink(fg);
    bool bg_ink = is_ink(bg);
    for (int py = 0; py < h; py++) {
        for (int px = 0; px < w; px++) {
            bool on = (bits[py * stride + px / 8] >> (7 - px % 8)) & 1u;
            mono_set(m, x + px, y + py, on ? fg_ink : bg_ink);
        }
    }
    m->dirty = true;
}

static void mono_flush(void *ctx) {
    display_mono_t *m = ctx;
    if (m->dirty && m->flush != NULL) {
        m->flush(m->flush_ctx, m);
    }
    m->dirty = false;
}

static const display_ops_t kMonoOps = {
    .fill_rect = mono_fill,
    .blit_mono = mono_blit,
    .flush = mono_flush,
};

void display_mono_init(display_mono_t *m, uint8_t *buf, int width, int height,
                       display_mono_flush_fn flush, void *flush_ctx) {
    m->display.ops = &kMonoOps;
    m->display.ctx = m;
    m->display.width = width;
    m->display.height = height;
    m->buf = buf;
    m->size = (size_t)width * (size_t)((height + 7) / 8);
    m->flush = flush;
    m->flush_ctx = flush_ctx;
    memset(buf, 0, m->size);
    m->dirty = true;
}

bool display_mono_pixel(const display_mono_t *m, int x, int y) {
    if (x < 0 || y < 0 || x >= m->display.width || y >= m->display.height) {
        return false;
    }
    return (m->buf[(size_t)(y / 8) * (size_t)m->display.width + (size_t)x] >> (y % 8)) & 1u;
}

// ---- 16-bit framebuffer -----------------------------------------------------------------------

static void fb16_fill(void *ctx, int x, int y, int w, int h, display_color_t c) {
    display_fb16_t *f = ctx;
    for (int py = y; py < y + h; py++) {
        for (int px = x; px < x + w; px++) {
            f->buf[py * f->display.width + px] = c;
        }
    }
}

static void fb16_blit(void *ctx, int x, int y, int w, int h, const uint8_t *bits,
                      display_color_t fg, display_color_t bg) {
    display_fb16_t *f = ctx;
    const int stride = (w + 7) / 8;
    for (int py = 0; py < h; py++) {
        for (int px = 0; px < w; px++) {
            bool on = (bits[py * stride + px / 8] >> (7 - px % 8)) & 1u;
            f->buf[(y + py) * f->display.width + x + px] = on ? fg : bg;
        }
    }
}

static void fb16_flush(void *ctx) { (void)ctx; }

static const display_ops_t kFb16Ops = {
    .fill_rect = fb16_fill,
    .blit_mono = fb16_blit,
    .flush = fb16_flush,
};

void display_fb16_init(display_fb16_t *f, uint16_t *buf, int width, int height) {
    f->display.ops = &kFb16Ops;
    f->display.ctx = f;
    f->display.width = width;
    f->display.height = height;
    f->buf = buf;
    memset(buf, 0, (size_t)width * (size_t)height * sizeof buf[0]);
}
