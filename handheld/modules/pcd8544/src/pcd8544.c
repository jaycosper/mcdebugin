#include "pcd8544.h"

// Instruction set (PCD8544 datasheet, Table 1). H = 0: basic, H = 1: extended.
#define CMD_FUNCTION_SET 0x20u  // | 0x01 extended (H), | 0x02 vertical, | 0x04 power down
#define CMD_EXTENDED     0x01u
#define CMD_DISPLAY      0x08u  // | 0x04 normal (D), | 0x05 inverse (D, E); 0x08 blank
#define DISPLAY_NORMAL   0x04u
#define DISPLAY_INVERSE  0x05u
#define CMD_SET_Y        0x40u  // | bank 0..5
#define CMD_SET_X        0x80u  // | column 0..83
#define EXT_TEMP_COEFF   0x04u  // | 0..3
#define EXT_BIAS         0x10u  // | 0..7; 4 = 1:48, the usual value for these modules
#define EXT_SET_VOP      0x80u  // | Vop 0..0x7F

#define RESET_US 10u  // datasheet minimum 100 ns

static void command(const pcd8544_t *p, const uint8_t *bytes, size_t n) {
    p->bus->write(p->bus->ctx, false, bytes, n);
}

// cppcheck-suppress constParameterCallback
static void flush_frame(void *ctx, const display_mono_t *m) {
    const pcd8544_t *p = ctx;
    static const uint8_t home[] = {CMD_SET_X, CMD_SET_Y};  // column 0, bank 0
    command(p, home, sizeof home);
    p->bus->write(p->bus->ctx, true, m->buf, m->size);
}

static void configure(const pcd8544_t *p) {
    const uint8_t seq[] = {
        CMD_FUNCTION_SET | CMD_EXTENDED,
        (uint8_t)(EXT_SET_VOP | (p->vop & 0x7Fu)),
        EXT_TEMP_COEFF,  // coefficient 0
        EXT_BIAS | 4u,
        CMD_FUNCTION_SET,
        (uint8_t)(CMD_DISPLAY | (p->inverse ? DISPLAY_INVERSE : DISPLAY_NORMAL)),
    };
    command(p, seq, sizeof seq);
}

void pcd8544_init(pcd8544_t *p, const display_bus_t *bus, uint8_t vop) {
    p->bus = bus;
    p->vop = vop & 0x7Fu;
    p->inverse = false;
    bus->reset(bus->ctx, true);
    bus->delay_us(bus->ctx, RESET_US);
    bus->reset(bus->ctx, false);
    bus->delay_us(bus->ctx, RESET_US);
    configure(p);
    display_mono_init(&p->mono, p->fb, PCD8544_WIDTH, PCD8544_HEIGHT, flush_frame, p);
    display_flush(&p->mono.display);
}

display_t *pcd8544_display(pcd8544_t *p) { return &p->mono.display; }

void pcd8544_set_contrast(pcd8544_t *p, uint8_t vop) {
    p->vop = vop & 0x7Fu;
    configure(p);
}

void pcd8544_set_inverse(pcd8544_t *p, bool on) {
    p->inverse = on;
    configure(p);
}
