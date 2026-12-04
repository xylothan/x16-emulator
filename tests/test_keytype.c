// Checks for typing characters as key events (src/keytype.c).

#include "keytype.h"
#include "support/harness.h"

#include <string.h>

static uint8_t tables[KEYTYPE_TABLES * KEYTYPE_TABLE_LEN];

static uint8_t *
table(int t, uint8_t modifiers)
{
	uint8_t *p = tables + t * KEYTYPE_TABLE_LEN;
	p[0] = modifiers;
	return p;
}

static bool
same(const keytype_event_t *got, int n, const keytype_event_t *want, int wn)
{
	if (n != wn) return false;
	for (int i = 0; i < n; i++)
		if (got[i].code != want[i].code || got[i].down != want[i].down) return false;
	return true;
}

int
main(void)
{
	keytype_event_t ev[KEYTYPE_MAX_EVENTS];
	memset(tables, 0, sizeof tables);
	uint8_t *plain = table(0, 0x00);
	uint8_t *shift = table(1, 0x01);
	uint8_t *altgr = table(2, 0x06);
	uint8_t *iso   = table(3, 0x80);
	uint8_t *ctrl  = table(4, 0x04);
	plain[0x1F] = 'A';
	shift[0x1F] = 0xC1;
	shift[0x02] = '"';
	altgr[0x0C] = '@';
	iso[0x1F]   = 'a';
	ctrl[0x1F]  = 0x01;
	plain[0x30] = '2';
	shift[0x30] = '2';

	int n = keytype_events(tables, 'A', ev);
	check(same(ev, n, (keytype_event_t[]){{0x1F, true}, {0x1F, false}}, 2), "unshifted key");

	n = keytype_events(tables, '"', ev);
	check(same(ev, n, (keytype_event_t[]){{KEYTYPE_LSHIFT, true}, {0x02, true}, {0x02, false},
	                                       {KEYTYPE_LSHIFT, false}}, 4), "Shift around the key");

	n = keytype_events(tables, '@', ev);
	check(same(ev, n, (keytype_event_t[]){{KEYTYPE_RALT, true}, {0x0C, true}, {0x0C, false},
	                                       {KEYTYPE_RALT, false}}, 4), "AltGr is Right Alt");

	n = keytype_events(tables, 0x01, ev);
	check(same(ev, n, (keytype_event_t[]){{KEYTYPE_LCTRL, true}, {0x1F, true}, {0x1F, false},
	                                       {KEYTYPE_LCTRL, false}}, 4), "Ctrl");

	n = keytype_events(tables, '2', ev);
	check(same(ev, n, (keytype_event_t[]){{0x30, true}, {0x30, false}}, 2), "fewest modifiers wins");

	check_eq(keytype_events(tables, 'a', ev), 0, "ISO tables are not used");
	check_eq(keytype_events(tables, 0xFF, ev), 0, "no key types it");

	n = keytype_events(tables, 0x0D, ev);
	check(same(ev, n, (keytype_event_t[]){{KEYTYPE_ENTER, true}, {KEYTYPE_ENTER, false}}, 2), "CR is Enter");

	return x16_test_summary("keytype");
}
