// Keypad matrix scan (console/hw keypad sheet; bench wiring console/docs/hw-spec.md §4).
//
//   rows    KP_ROW0-4 = PE2-PE6, open-drain outputs, driven low one at a time
//   columns KP_COL0-5 = PF0-PF5, inputs with the MCU pull-ups; a pressed key pulls its column
//           low through its diode
#ifndef KEYPAD_HW_H
#define KEYPAD_HW_H

#include <stdint.h>

void keypad_hw_init(void);
// One scan of the whole matrix (about 30 us): bit row * 6 + column set for each key down
// (modules/keypad).
uint32_t keypad_hw_scan(void);

#endif  // KEYPAD_HW_H
