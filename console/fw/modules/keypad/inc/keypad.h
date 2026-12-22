// Console keypad (requirements 4.3): 26 keys in a 5 x 6 matrix, console/hw keypad sheet.
//
// Matrix bit (row r, column c) = r * KEYPAD_COLS + c. Hex digit n sits at (n / 4, n % 4); F1-F4
// (the function keys under the display) are column 4 of rows 0-3; row 4 is the keys labelled
// A1-A5 and ENTER on the board: A1 UP, A2 LEFT, A3 RIGHT, A4 DOWN (the column right of the hex
// keys, top to bottom), A5 ESC (right of 0). Column 5 has only ENTER.
//
// The board scans the matrix (a mask of the keys down) and passes it to keypad_update() every
// millisecond or so; keypad_next() then returns each newly pressed key once. A change of the
// mask counts only after it has been steady for KEYPAD_DEBOUNCE_US, so contact bounce is ignored.
// Keys held at start-up count only once released and pressed again.
#ifndef KEYPAD_H
#define KEYPAD_H

#include <stdbool.h>
#include <stdint.h>

#define KEYPAD_ROWS        5
#define KEYPAD_COLS        6
#define KEYPAD_DEBOUNCE_US 20000u

typedef enum {
    KEY_0,
    KEY_1,
    KEY_2,
    KEY_3,
    KEY_4,
    KEY_5,
    KEY_6,
    KEY_7,  // hex digits are their value
    KEY_8,
    KEY_9,
    KEY_A,
    KEY_B,
    KEY_C,
    KEY_D,
    KEY_E,
    KEY_F,
    KEY_F1,
    KEY_F2,
    KEY_F3,
    KEY_F4,     // function keys under the display, left to right
    KEY_UP,     // A1
    KEY_LEFT,   // A2
    KEY_RIGHT,  // A3
    KEY_DOWN,   // A4
    KEY_ESC,    // A5
    KEY_ENTER,
    KEY_COUNT,
    KEY_NONE = 0xFF,
} keypad_key_t;

typedef struct {
    uint32_t raw;      // last scanned mask
    uint32_t stable;   // debounced mask
    uint32_t pending;  // pressed, not yet returned by keypad_next()
    uint32_t since_us;
    bool started;
} keypad_t;

void keypad_init(keypad_t *k);
// mask: bit r * KEYPAD_COLS + c set while the key at (row r, column c) is down.
void keypad_update(keypad_t *k, uint32_t mask, uint32_t now_us);
// The next newly pressed key (matrix order), or KEY_NONE.
keypad_key_t keypad_next(keypad_t *k);

keypad_key_t keypad_key_at(int row, int col);  // KEY_NONE outside the matrix
// "0".."F", "F1".."F4", "UP", "LEFT", "RIGHT", "DOWN", "ESC", "ENTER"
const char *keypad_key_name(keypad_key_t key);
// Name to key, case-insensitive; the board labels A1-A5 work too. False if unknown.
bool keypad_key_parse(const char *name, keypad_key_t *out);

#endif  // KEYPAD_H
