// Keypad matrix scan (console/hw keypad sheet; bench pins in bsp_pins.h):
//   rows    KP_ROW0-4 = GP26-GP30, driven low one at a time, high impedance otherwise
//   columns KP_COL0-5 = GP31-GP36, inputs with pull-ups; a pressed key pulls its column low
//           through its diode
#ifndef KEYPAD_HW_H
#define KEYPAD_HW_H

#include <stdint.h>

void keypad_hw_init(void);
// One scan of the whole matrix (about 30 us): bit row * 6 + column set for each key down
// (modules/keypad).
uint32_t keypad_hw_scan(void);

#endif  // KEYPAD_HW_H
