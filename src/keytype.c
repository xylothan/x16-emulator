// Typing a character as X16 key events, from the KERNAL's active layout.

#include "keytype.h"

// Modifier state bits (x16-rom kernal/drivers/x16/ps2kbd.s).
#define MOD_SHIFT 0x01
#define MOD_ALT   0x02
#define MOD_CTRL  0x04
#define MOD_WIN   0x08
#define MOD_ALTGR (MOD_ALT | MOD_CTRL)
#define MOD_OTHER 0xF0 // Caps, 40/80, ISO mode: never typed

// The modifier keys that produce state m; RALT is AltGr (modifier_key_codes).
static int
modifier_keys(uint8_t m, uint8_t *keys)
{
	int n = 0;
	if (m & MOD_SHIFT) keys[n++] = KEYTYPE_LSHIFT;
	if ((m & MOD_ALTGR) == MOD_ALTGR) {
		keys[n++] = KEYTYPE_RALT;
	} else {
		if (m & MOD_ALT) keys[n++] = KEYTYPE_LALT;
		if (m & MOD_CTRL) keys[n++] = KEYTYPE_LCTRL;
	}
	if (m & MOD_WIN) keys[n++] = KEYTYPE_LGUI;
	return n;
}

int
keytype_events(const uint8_t *tables, uint8_t c, keytype_event_t *out)
{
	if (c == 0x0D) {
		out[0] = (keytype_event_t){KEYTYPE_ENTER, true};
		out[1] = (keytype_event_t){KEYTYPE_ENTER, false};
		return 2;
	}
	int best_key = 0, best_cost = 99;
	uint8_t best_mods[4];
	for (int t = 0; t < KEYTYPE_TABLES; t++) {
		const uint8_t *table = tables + t * KEYTYPE_TABLE_LEN;
		uint8_t m = table[0];
		if (m & MOD_OTHER) continue;
		uint8_t mods[4];
		int cost = modifier_keys(m, mods);
		if (cost >= best_cost) continue;
		for (int k = 1; k < KEYTYPE_TABLE_LEN; k++) {
			if (table[k] == c) {
				best_key  = k;
				best_cost = cost;
				for (int i = 0; i < cost; i++) best_mods[i] = mods[i];
				break;
			}
		}
	}
	if (!best_key) return 0;
	int n = 0;
	for (int i = 0; i < best_cost; i++) out[n++] = (keytype_event_t){best_mods[i], true};
	out[n++] = (keytype_event_t){(uint8_t)best_key, true};
	out[n++] = (keytype_event_t){(uint8_t)best_key, false};
	for (int i = best_cost - 1; i >= 0; i--) out[n++] = (keytype_event_t){best_mods[i], false};
	return n;
}
