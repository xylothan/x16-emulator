// Typing a character as X16 key events, from the KERNAL's active layout.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// The decoded layout the KERNAL looks keys up in: bank 0 $A000, 11 tables of
// 128 bytes; byte 0 of a table is its modifier state, byte n the character
// for key code n (x16-rom kernal/drivers/x16/ps2kbd.s, find_table).
#define KEYTYPE_TABLES    11
#define KEYTYPE_TABLE_LEN 128

// X16 key codes (x16-rom inc/keycode.inc).
#define KEYTYPE_ENTER  0x2B
#define KEYTYPE_LSHIFT 0x2C
#define KEYTYPE_LCTRL  0x3A
#define KEYTYPE_LGUI   0x3B
#define KEYTYPE_LALT   0x3C
#define KEYTYPE_RALT   0x3E

#define KEYTYPE_MAX_EVENTS 8

typedef struct {
	uint8_t code;
	bool    down;
} keytype_event_t;

// The key presses that type byte c in PETSCII mode: modifiers down, the key
// down and up, modifiers up. Returns the number of events, 0 if no key types c.
int keytype_events(const uint8_t *tables, uint8_t c, keytype_event_t *out);
