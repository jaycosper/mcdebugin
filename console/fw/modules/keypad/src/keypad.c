#include "keypad.h"

#include <ctype.h>
#include <string.h>

static const uint8_t kMatrix[KEYPAD_ROWS][KEYPAD_COLS] = {
    {KEY_0, KEY_1, KEY_2, KEY_3, KEY_F1},         {KEY_4, KEY_5, KEY_6, KEY_7, KEY_F2},
    {KEY_8, KEY_9, KEY_A, KEY_B, KEY_F3},         {KEY_C, KEY_D, KEY_E, KEY_F, KEY_F4},
    {KEY_A0, KEY_A1, KEY_A2, KEY_ESC, KEY_ENTER},
};

static const char *const kNames[KEY_COUNT] = {
    "0", "1", "2", "3",  "4",  "5",  "6",  "7",  "8",  "9",  "A",   "B",     "C",
    "D", "E", "F", "F1", "F2", "F3", "F4", "a0", "a1", "a2", "ESC", "ENTER",
};

void keypad_init(keypad_t *k) { memset(k, 0, sizeof *k); }

void keypad_update(keypad_t *k, uint32_t mask, uint32_t now_us) {
    if (!k->started) {
        // keys already down at start count as down: no press until released and pressed again
        k->started = true;
        k->raw = k->stable = mask;
        k->since_us = now_us;
        return;
    }
    if (mask != k->raw) {
        k->raw = mask;
        k->since_us = now_us;
        return;
    }
    if (mask != k->stable && now_us - k->since_us >= KEYPAD_DEBOUNCE_US) {
        k->pending |= mask & ~k->stable;
        k->stable = mask;
    }
}

keypad_key_t keypad_next(keypad_t *k) {
    for (int bit = 0; bit < KEYPAD_ROWS * KEYPAD_COLS; bit++) {
        if (k->pending & (1u << bit)) {
            k->pending &= ~(1u << bit);
            return keypad_key_at(bit / KEYPAD_COLS, bit % KEYPAD_COLS);
        }
    }
    return KEY_NONE;
}

keypad_key_t keypad_key_at(int row, int col) {
    if (row < 0 || row >= KEYPAD_ROWS || col < 0 || col >= KEYPAD_COLS) {
        return KEY_NONE;
    }
    return (keypad_key_t)kMatrix[row][col];
}

const char *keypad_key_name(keypad_key_t key) { return key < KEY_COUNT ? kNames[key] : "?"; }

bool keypad_key_parse(const char *name, keypad_key_t *out) {
    for (int i = 0; i < KEY_COUNT; i++) {
        const char *a = kNames[i];
        const char *b = name;
        while (*a != '\0' && tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
            a++;
            b++;
        }
        if (*a == '\0' && *b == '\0') {
            *out = (keypad_key_t)i;
            return true;
        }
    }
    return false;
}
