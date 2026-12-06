// PCD8544 driver: Nokia 5110 / 3310 graphic LCD, 84 x 48 pixels, monochrome, SPI write-only.
//
// Draw through pcd8544_display() (a display_t over a 1-bit framebuffer); display_flush() sends
// the whole 504-byte frame. The panel is reached through a display_bus_t (SPI with D/C, reset).
//
// The PCD8544 takes SPI mode 0 at up to 4 MHz and 2.7-3.3 V. Contrast (Vop) differs a lot between
// modules: if the screen is blank, raise it; if it is all dark, lower it.
#ifndef PCD8544_H
#define PCD8544_H

#include "display.h"

#define PCD8544_WIDTH       84
#define PCD8544_HEIGHT      48
#define PCD8544_FB_BYTES    (PCD8544_WIDTH * PCD8544_HEIGHT / 8)
#define PCD8544_MAX_HZ      4000000u
#define PCD8544_DEFAULT_VOP 0x38u  // 0..0x7F

typedef struct {
    const display_bus_t *bus;
    display_mono_t mono;
    uint8_t fb[PCD8544_FB_BYTES];
    uint8_t vop;
    bool inverse;
} pcd8544_t;

// Reset the controller, configure it (bias 1:48, temperature coefficient 0, the given Vop) and
// send a blank frame.
void pcd8544_init(pcd8544_t *p, const display_bus_t *bus, uint8_t vop);
display_t *pcd8544_display(pcd8544_t *p);
void pcd8544_set_contrast(pcd8544_t *p, uint8_t vop);
void pcd8544_set_inverse(pcd8544_t *p, bool on);  // swap ink and paper on the glass

#endif  // PCD8544_H
