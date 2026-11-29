// PSG save-state chunk (src/vera_psg.c): version 3, and the older version 2,
// without the bytes held for the scan, and version 1, also without the DAC sum.
#include "vera_psg.h"
#include "savestate.h"

#include <stdio.h>
#include <string.h>

static int g_fails = 0;

static void
check(int cond, const char *msg)
{
	printf("%s: %s\n", cond ? "ok  " : "FAIL", msg);
	if (!cond) {
		g_fails++;
	}
}

static void
put_le(uint8_t *p, uint32_t v, int n)
{
	for (int i = 0; i < n; i++) {
		p[i] = (uint8_t)(v >> (8 * i));
	}
}

static uint32_t
get_le(const uint8_t *p, int n)
{
	uint32_t v = 0;
	for (int i = 0; i < n; i++) {
		v |= (uint32_t)p[i] << (8 * i);
	}
	return v;
}

// Version 3 bytes after version 2's: the flag, then two masks of 8 bytes and
// 64 held bytes.
#define V3_TAIL (1 + 2 * (8 + 64))

static size_t
as_older(const ss_writer *v3, uint8_t *out, size_t drop, uint16_t version)
{
	const size_t len = v3->len - drop;
	memcpy(out, v3->data, len);
	put_le(out + 4, version, 2);
	put_le(out + 8, get_le(v3->data + 8, 4) - (uint32_t)drop, 4);
	return len;
}

static bool
load(const uint8_t *data, size_t len)
{
	ss_reader r;
	ss_reader_init(&r, data, len);
	psg_state_load(&r);
	return !r.failed && r.pos == len;
}

static void
save(ss_writer *w)
{
	ss_writer_rewind(w);
	psg_state_save(w);
}

int
main(void)
{
	psg_reset();
	for (int ch = 0; ch < 3; ch++) {
		psg_writereg((uint8_t)(ch * 4 + 0), (uint8_t)(0x34 + ch));
		psg_writereg((uint8_t)(ch * 4 + 1), 0x12);
		psg_writereg((uint8_t)(ch * 4 + 2), 0xFF);
		psg_writereg((uint8_t)(ch * 4 + 3), (uint8_t)(0x20 + ch * 0x40));
	}
	int16_t buf[2 * 256];
	psg_render(buf, 256);
	// Held for the render in progress (voice 2's volume, read at 10), and for
	// the next as well (voice 0's FREQ L, read at -2).
	psg_writereg_at(2 * 4 + 2, 0x80, 100);
	psg_writereg_at(0, 0x99, 512);

	ss_writer v3;
	ss_writer_init(&v3, false, NULL);
	psg_state_save(&v3);
	check(!v3.failed && get_le(v3.data + 4, 2) == 3, "the PSG saves as chunk version 3");

	int16_t want[2 * 4], got[2 * 4];
	psg_render(want, 4);

	ss_writer again;
	ss_writer_init(&again, false, NULL);
	psg_reset();
	check(load(v3.data, v3.len), "the version 3 chunk loads");
	save(&again);
	check(again.len == v3.len && memcmp(again.data, v3.data, v3.len) == 0, "version 3 round-trips byte for byte");
	psg_render(got, 4);
	check(memcmp(got, want, sizeof want) == 0, "the held bytes reach the renders after a load");

	// Version 2 rendered a sample ahead and kept its sum for the next.
	uint8_t v2[4096];
	check(v3.len <= sizeof v2, "the chunk fits the buffer");
	const size_t v2_len = as_older(&v3, v2, V3_TAIL, 2);
	put_le(v2 + v2_len - 4, 0x0123, 2);
	put_le(v2 + v2_len - 2, 0xFEDC, 2);
	psg_reset();
	check(load(v2, v2_len), "a version 2 chunk loads and closes cleanly");
	ss_writer before;
	ss_writer_init(&before, false, NULL);
	save(&before);
	psg_render(got, 1);
	check(got[0] == 0x0123 && got[1] == (int16_t)0xFEDC, "version 2's first render gives its DAC sum");
	save(&again);
	check(again.len == before.len && memcmp(again.data + SS_CHUNK_HEADER, before.data + SS_CHUNK_HEADER, 16 * 14) == 0,
	      "and steps no voice");

	// Voice 2's volume is read at 10: a write before or after that, in the
	// window after a version 2 load, reaches the render after the one it held.
	int16_t first[2 * 2], later[2 * 2];
	psg_reset();
	load(v2, v2_len);
	psg_writereg_at(2 * 4 + 2, 0xFF, 1);
	psg_render(first, 2);
	psg_reset();
	load(v2, v2_len);
	psg_writereg_at(2 * 4 + 2, 0xFF, 100);
	psg_render(later, 2);
	check(first[2] == later[2] && first[3] == later[3], "a write after a version 2 load reaches the next render");

	uint8_t v1[4096];
	const size_t v1_len = as_older(&v3, v1, V3_TAIL + 4, 1);
	psg_reset();
	check(load(v1, v1_len), "a version 1 chunk, 4 bytes shorter again, loads and closes cleanly");
	psg_render(got, 1);
	check(got[0] == 0 && got[1] == 0, "version 1's first render is silent");

	uint8_t bad[4096];
	size_t  bad_len = as_older(&v3, bad, 2, 1);
	check(!load(bad, bad_len), "a version 1 chunk of the wrong length fails");
	bad_len = as_older(&v3, bad, V3_TAIL + 2, 2);
	check(!load(bad, bad_len), "a version 2 chunk 2 bytes short fails");
	bad_len = as_older(&v3, bad, 8, 3);
	check(!load(bad, bad_len), "a version 3 chunk 8 bytes short fails");

	ss_writer_free(&v3);
	ss_writer_free(&again);
	ss_writer_free(&before);
	printf("%s\n", g_fails ? "SOME CHECKS FAILED" : "all checks passed");
	return g_fails ? 1 : 0;
}
