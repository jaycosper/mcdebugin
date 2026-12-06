#include "st7796.h"

// Commands (ST7796S datasheet §6)
#define CMD_SWRESET 0x01u
#define CMD_SLPOUT  0x11u
#define CMD_NORON   0x13u
#define CMD_INVOFF  0x20u
#define CMD_INVON   0x21u
#define CMD_DISPON  0x29u
#define CMD_CASET   0x2Au
#define CMD_RASET   0x2Bu
#define CMD_RAMWR   0x2Cu
#define CMD_MADCTL  0x36u
#define CMD_COLMOD  0x3Au

// MADCTL bits
#define MAD_MY  0x80u
#define MAD_MX  0x40u
#define MAD_MV  0x20u
#define MAD_BGR 0x08u

#define COLMOD_RGB565 0x55u

#define RESET_PULSE_US 20u      // datasheet minimum 10 µs
#define RESET_WAIT_US  120000u  // after a reset or sleep out
#define DISPON_WAIT_US 20000u

#define CHUNK_PX 64u  // pixels per bus write

static void command(const st7796_t *p, uint8_t cmd, const uint8_t *args, size_t n) {
    p->bus->write(p->bus->ctx, false, &cmd, 1);
    if (n > 0) {
        p->bus->write(p->bus->ctx, true, args, n);
    }
}

static void delay(const st7796_t *p, uint32_t us) { p->bus->delay_us(p->bus->ctx, us); }

// Window (inclusive corners) for the next pixels, then start a memory write.
static void window(const st7796_t *p, int x, int y, int w, int h) {
    unsigned x1 = (unsigned)(x + w - 1);
    unsigned y1 = (unsigned)(y + h - 1);
    const uint8_t ca[4] = {(uint8_t)((unsigned)x >> 8), (uint8_t)x, (uint8_t)(x1 >> 8),
                           (uint8_t)x1};
    const uint8_t ra[4] = {(uint8_t)((unsigned)y >> 8), (uint8_t)y, (uint8_t)(y1 >> 8),
                           (uint8_t)y1};
    command(p, CMD_CASET, ca, sizeof ca);
    command(p, CMD_RASET, ra, sizeof ra);
    command(p, CMD_RAMWR, NULL, 0);
}

// cppcheck-suppress constParameterCallback
static void fill_rect(void *ctx, int x, int y, int w, int h, display_color_t c) {
    const st7796_t *p = ctx;
    uint8_t buf[CHUNK_PX * 2u];
    for (unsigned i = 0; i < CHUNK_PX; i++) {
        buf[2u * i] = (uint8_t)(c >> 8);
        buf[2u * i + 1u] = (uint8_t)c;
    }
    window(p, x, y, w, h);
    for (uint32_t left = (uint32_t)w * (uint32_t)h; left > 0;) {
        uint32_t n = left < CHUNK_PX ? left : CHUNK_PX;
        p->bus->write(p->bus->ctx, true, buf, n * 2u);
        left -= n;
    }
}

// cppcheck-suppress constParameterCallback
static void blit_mono(void *ctx, int x, int y, int w, int h, const uint8_t *bits,
                      display_color_t fg, display_color_t bg) {
    const st7796_t *p = ctx;
    const int stride = (w + 7) / 8;
    uint8_t buf[CHUNK_PX * 2u];
    unsigned n = 0;
    window(p, x, y, w, h);
    for (int py = 0; py < h; py++) {
        for (int px = 0; px < w; px++) {
            bool on = (bits[py * stride + px / 8] >> (7 - px % 8)) & 1u;
            display_color_t c = on ? fg : bg;
            buf[2u * n] = (uint8_t)(c >> 8);
            buf[2u * n + 1u] = (uint8_t)c;
            if (++n == CHUNK_PX) {
                p->bus->write(p->bus->ctx, true, buf, sizeof buf);
                n = 0;
            }
        }
    }
    if (n > 0) {
        p->bus->write(p->bus->ctx, true, buf, n * 2u);
    }
}

static void flush(void *ctx) { (void)ctx; }

static const display_ops_t kOps = {
    .fill_rect = fill_rect,
    .blit_mono = blit_mono,
    .flush = flush,
};

static void apply_madctl(st7796_t *p) {
    static const uint8_t kRot[4] = {MAD_MX, MAD_MV, MAD_MY, MAD_MX | MAD_MY | MAD_MV};
    uint8_t m = (uint8_t)(kRot[p->cfg.rotation & 3u] | (p->cfg.bgr ? MAD_BGR : 0u));
    command(p, CMD_MADCTL, &m, 1);
    bool landscape = (p->cfg.rotation & 1u) != 0u;
    p->display.width = landscape ? ST7796_NATIVE_H : ST7796_NATIVE_W;
    p->display.height = landscape ? ST7796_NATIVE_W : ST7796_NATIVE_H;
}

void st7796_init(st7796_t *p, const display_bus_t *bus, const st7796_config_t *cfg) {
    p->bus = bus;
    p->cfg = *cfg;
    p->cfg.rotation &= 3u;
    p->display.ops = &kOps;
    p->display.ctx = p;

    bus->reset(bus->ctx, true);
    delay(p, RESET_PULSE_US);
    bus->reset(bus->ctx, false);
    delay(p, RESET_WAIT_US);
    command(p, CMD_SWRESET, NULL, 0);
    delay(p, RESET_WAIT_US);
    command(p, CMD_SLPOUT, NULL, 0);
    delay(p, RESET_WAIT_US);
    const uint8_t colmod = COLMOD_RGB565;
    command(p, CMD_COLMOD, &colmod, 1);
    apply_madctl(p);
    command(p, p->cfg.invert ? CMD_INVON : CMD_INVOFF, NULL, 0);
    command(p, CMD_NORON, NULL, 0);
    display_clear(&p->display, DISPLAY_BLACK);
    command(p, CMD_DISPON, NULL, 0);
    delay(p, DISPON_WAIT_US);
}

display_t *st7796_display(st7796_t *p) { return &p->display; }

void st7796_set_rotation(st7796_t *p, uint8_t rotation) {
    p->cfg.rotation = rotation & 3u;
    apply_madctl(p);
}

void st7796_set_bgr(st7796_t *p, bool bgr) {
    p->cfg.bgr = bgr;
    apply_madctl(p);
}

void st7796_set_invert(st7796_t *p, bool invert) {
    p->cfg.invert = invert;
    command(p, invert ? CMD_INVON : CMD_INVOFF, NULL, 0);
}
