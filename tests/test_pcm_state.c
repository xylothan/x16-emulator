// PCM save-state chunk (src/vera_pcm.c): version 2, and the older version 1,
// without the fetch in progress or a rate held for the next render.
#include "vera_pcm.h"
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

// Version 2 bytes after version 1's: the fetch's state, clock, start flag, read
// data, two samples, the late writes and the held rate.
#define V2_TAIL (4 + 2 * 2 + 3 + 2)

static size_t
as_older(const ss_writer *v2, uint8_t *out, size_t drop, uint16_t version)
{
	const size_t len = v2->len - drop;
	memcpy(out, v2->data, len);
	put_le(out + 4, version, 2);
	put_le(out + 8, get_le(v2->data + 8, 4) - (uint32_t)drop, 4);
	return len;
}

static bool
load(const uint8_t *data, size_t len)
{
	ss_reader r;
	ss_reader_init(&r, data, len);
	pcm_state_load(&r);
	return !r.failed && r.pos == len;
}

static void
save(ss_writer *w)
{
	ss_writer_rewind(w);
	pcm_state_save(w);
}

static uint8_t image[8192];

int
main(void)
{
	pcm_reset();
	pcm_write_ctrl(0x3F);
	pcm_write_rate(128);
	for (int i = 0; i < 8; i++) {
		pcm_write_fifo((uint8_t)(0x10 + i));
	}
	int16_t buf[2 * 4];
	pcm_render(buf, 2);
	// The second render's fetch has taken 2 of its 4 bytes, and a rate write
	// waits for the render after.
	pcm_write_rate_at(64, 511);

	ss_writer v2;
	ss_writer_init(&v2, false, NULL);
	pcm_state_save(&v2);
	check(!v2.failed && get_le(v2.data + 4, 2) == 2, "the PCM saves as chunk version 2");

	int16_t want[2 * 4], got[2 * 4];
	pcm_write_fifo_at(0x99, 2);
	pcm_render(want, 4);

	ss_writer again;
	ss_writer_init(&again, false, NULL);
	pcm_reset();
	check(load(v2.data, v2.len), "the version 2 chunk loads");
	save(&again);
	check(again.len == v2.len && memcmp(again.data, v2.data, v2.len) == 0, "version 2 round-trips byte for byte");
	pcm_write_fifo_at(0x99, 2);
	pcm_render(got, 4);
	check(memcmp(got, want, sizeof want) == 0, "the fetch in progress resumes after a load");

	check(v2.len <= sizeof image, "the chunk fits the buffer");
	const size_t v1_len = as_older(&v2, image, V2_TAIL, 1);
	pcm_reset();
	check(load(image, v1_len), "a version 1 chunk, 13 bytes shorter, loads and closes cleanly");
	pcm_render(got, 1);
	check(got[0] == 0x1110 && got[1] == 0x1312, "version 1 outputs its last sample");

	size_t bad_len = as_older(&v2, image, V2_TAIL - 1, 1);
	check(!load(image, bad_len), "a version 1 chunk of the wrong length fails");
	bad_len = as_older(&v2, image, 1, 2);
	check(!load(image, bad_len), "a version 2 chunk 1 byte short fails");

	ss_writer_free(&v2);
	ss_writer_free(&again);
	printf("%s\n", g_fails ? "SOME CHECKS FAILED" : "all checks passed");
	return g_fails ? 1 : 0;
}
