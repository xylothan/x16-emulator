// Commander X16 Emulator
// Copyright (c) 2020 Frank van den Hoef
// All rights reserved. License: 2-clause BSD

#include "vera_pcm.h"
#include "savestate.h"
#include <stdio.h>
#include <string.h>

static uint8_t  fifo[PCM_FIFO_SIZE];
static unsigned fifo_wridx;

static uint8_t ctrl;
static uint8_t rate;
// A rate write that lands after this render's step (pcm.v:62-71) and before
// the call that renders it waits for the step after.
static bool    rate_late;
static uint8_t rate_next;

static uint8_t volume_lut[16] = {0, 1, 2, 3, 4, 5, 6, 8, 11, 14, 18, 23, 30, 38, 49, 64};

static uint8_t phase;

// The fetch (pcm.v:85-185), run a clock at a time. Clock x counts from the last
// render call: the render's new_sample is seen at x = -2 and each later state
// takes one clock. A FIFO write that lands at x is seen from x on, a control
// write from x - 1. Clocks before 0 are run by the render call, the rest when an
// access needs them or at the next call.
enum { F_IDLE, F_L_7_0, F_L_15_8, F_R_7_0, F_R_15_8, F_DONE };
#define FX_START (-2)
#define FX_END   6 // past the last state of a 4-byte fetch and the IDLE after it

struct fetch {
	unsigned rdidx, cnt;
	int16_t  cur_l, cur_r; // the output, left_output_r / right_output_r
	uint8_t  state;
	int8_t   x;            // the next clock to run
	bool     start;        // new_sample, at FX_START
	uint8_t  rd;           // FIFO read data
	uint16_t l, r;         // left_sample_r / right_sample_r
	// The last late_n writes, which landed before the render call at clock
	// late[i] of this fetch.
	uint8_t  late_n;
	int8_t   late[2];
};
static struct fetch fs;

// Debugger oscilloscope capture. `scope_armed` counts down in pcm_render() and
// is refreshed by pcm_debug_scope_read(), so capture stops by itself once the
// debugger stops looking (see vera_pcm.h).
#define PCM_SCOPE_ARM_SAMPLES 24576 // ~0.5 s at 48828 Hz

static int16_t  scope_buf[PCM_SCOPE_STREAMS][PCM_SCOPE_SAMPLES];
static unsigned scope_wridx;
static unsigned scope_armed;

static void
fetch_step(struct fetch *f)
{
	unsigned hidden = 0;
	for (unsigned i = 0; i < f->late_n; i++) {
		hidden += f->late[i] > f->x;
	}
	const bool empty = f->cnt == hidden;
	const bool wide = ctrl & 0x20, stereo = ctrl & 0x10;
	uint8_t next = f->state;
	bool read = false;

	switch (f->state) {
		case F_IDLE:
			// pcm.v:104-108: an empty FIFO forces the output to zero.
			if (empty) {
				f->cur_l = 0;
				f->cur_r = 0;
			}
			if (f->start && !empty) {
				f->l = 0;
				f->r = 0;
				next = F_L_7_0;
				read = true;
			}
			break;
		case F_L_7_0:
			f->l = (uint16_t)((f->l & 0xFF00) | f->rd);
			next = wide ? F_L_15_8 : stereo ? F_R_7_0 : F_DONE;
			read = wide || stereo;
			break;
		case F_L_15_8:
			f->l = (uint16_t)((f->l & 0x00FF) | f->rd << 8);
			next = stereo ? F_R_7_0 : F_DONE;
			read = stereo;
			break;
		case F_R_7_0:
			f->r = (uint16_t)((f->r & 0xFF00) | f->rd);
			next = wide ? F_R_15_8 : F_DONE;
			read = wide;
			break;
		case F_R_15_8:
			f->r = (uint16_t)((f->r & 0x00FF) | f->rd << 8);
			next = F_DONE;
			break;
		case F_DONE: {
			const int16_t l = (int16_t)(wide ? f->l : f->l << 8);
			f->cur_l = l;
			f->cur_r = !stereo ? l : (int16_t)(wide ? f->r : f->r << 8);
			next = F_IDLE;
			break;
		}
	}
	// pcm.v:165-168: a fetch that finds the FIFO empty is dropped.
	if (f->state != F_DONE && empty) {
		read = false;
		next = F_IDLE;
	}
	if (read) {
		f->rd = fifo[f->rdidx];
		f->rdidx = (f->rdidx + 1) % PCM_FIFO_SIZE;
		f->cnt--;
	}
	f->state = next;
	f->start = false;
	f->x++;
	if (f->x > 0) {
		f->late_n = 0;
	}
}

// Every clock before `until`.
static void
fetch_run(struct fetch *f, int until)
{
	while (f->x < until && f->x < FX_END) {
		fetch_step(f);
	}
}

static bool
late(unsigned clocks)
{
	return clocks > PCM_FIFO_LATE;
}

// The clock up to which an access at `clocks` runs the fetch: 0, while nothing
// renders, and from late on, is after it.
static int
fetch_until(unsigned clocks)
{
	return clocks == 0 || late(clocks) ? FX_END : (int)clocks;
}

// A flag read sees the FIFO 4 clocks before a write made at the same moment
// lands (top.v:227, timed on the 49.0.6 netlist).
#define PCM_READ_EARLY 4

static int
read_until(unsigned clocks)
{
	return clocks == 0 || late(clocks) ? FX_END : (int)clocks - PCM_READ_EARLY;
}

static void
fifo_reset(void)
{
	fifo_wridx = 0;
	fs.rdidx   = 0;
	fs.cnt     = 0;
	fs.rd      = 0;
	fs.late_n  = 0;
}

void
pcm_reset(void)
{
	memset(&fs, 0, sizeof fs);
	fs.x = FX_END;
	fifo_reset();
	ctrl      = 0;
	rate      = 0;
	rate_late = false;
	rate_next = 0;
	phase     = 0;
	memset(scope_buf, 0, sizeof(scope_buf));
	scope_wridx = 0;
}

void
pcm_write_ctrl_at(uint8_t val, unsigned clocks)
{
	const int until = fetch_until(clocks);
	fetch_run(&fs, until - 1);
	ctrl = val & 0x3F;
	if (val & 0x80) {
		fetch_run(&fs, until);
		fifo_reset();
	}
	// pcm.v:104-108: an empty FIFO forces the output to zero at once.
	if (fs.x >= FX_END && fs.cnt == 0) {
		fs.cur_l = 0;
		fs.cur_r = 0;
	}
}

void
pcm_write_ctrl(uint8_t val)
{
	pcm_write_ctrl_at(val, PCM_BETWEEN_RENDERS);
}

uint8_t
pcm_read_ctrl_at(unsigned clocks)
{
	struct fetch f = fs;
	fetch_run(&f, read_until(clocks));
	uint8_t result = ctrl;
	if (f.cnt == PCM_FIFO_SIZE - 1) {
		result |= 0x80;
	}
	if (f.cnt == 0) {
		result |= 0x40;
	}
	return result;
}

uint8_t
pcm_read_ctrl(void)
{
	return pcm_read_ctrl_at(PCM_BETWEEN_RENDERS);
}

void
pcm_write_rate_at(uint8_t val, unsigned clocks)
{
	if (late(clocks)) {
		rate_late = true;
		rate_next = val;
	} else {
		rate = val;
		rate_late = false;
	}
}

void
pcm_write_rate(uint8_t val)
{
	pcm_write_rate_at(val, PCM_BETWEEN_RENDERS);
}

uint8_t
pcm_read_rate(void)
{
	return rate_late ? rate_next : rate;
}

void
pcm_write_fifo_at(uint8_t val, unsigned clocks)
{
	fetch_run(&fs, fetch_until(clocks));
	if (fs.cnt < PCM_FIFO_SIZE - 1) {
		fifo[fifo_wridx] = val;
		fifo_wridx = (fifo_wridx + 1) % PCM_FIFO_SIZE;
		fs.cnt++;
		if (late(clocks)) {
			if (fs.late_n == 2) {
				fs.late[0] = fs.late[1];
				fs.late_n = 1;
			}
			fs.late[fs.late_n++] = (int8_t)((int)clocks - 512);
		}
	}
}

void
pcm_write_fifo(uint8_t val)
{
	pcm_write_fifo_at(val, PCM_BETWEEN_RENDERS);
}

bool
pcm_is_fifo_almost_empty_at(unsigned clocks)
{
	// The rest of a fetch takes at most 4 bytes and adds none.
	if (fs.cnt < 1024) {
		return true;
	}
	if (fs.cnt >= 1024 + 4) {
		return false;
	}
	struct fetch f = fs;
	fetch_run(&f, read_until(clocks));
	return f.cnt < 1024;
}

bool
pcm_is_fifo_almost_empty(void)
{
	return pcm_is_fifo_almost_empty_at(PCM_BETWEEN_RENDERS);
}

bool
pcm_is_fifo_empty_at(unsigned clocks)
{
	struct fetch f = fs;
	fetch_run(&f, read_until(clocks));
	return f.cnt == 0;
}

bool
pcm_is_fifo_empty(void)
{
	return pcm_is_fifo_empty_at(PCM_BETWEEN_RENDERS);
}

void
pcm_render(int16_t *buf, unsigned num_samples)
{
	while (num_samples--) {
		fetch_run(&fs, FX_END);
		// audio.v:94-104: the DAC takes the output at the start of a sample,
		// before this sample's fetch, scaled by the volume at that moment.
		// pcm.v:217, 221: the product's bits 21:6, an arithmetic shift.
		*(buf++) = (int16_t)(((int32_t)fs.cur_l * volume_lut[ctrl & 0xF]) >> 6);
		*(buf++) = (int16_t)(((int32_t)fs.cur_r * volume_lut[ctrl & 0xF]) >> 6);

		if (scope_armed > 0) {
			scope_buf[PCM_SCOPE_L][scope_wridx] = buf[-2];
			scope_buf[PCM_SCOPE_R][scope_wridx] = buf[-1];
			scope_wridx = (scope_wridx + 1) & (PCM_SCOPE_SAMPLES - 1);
			scope_armed--;
		}

		// pcm.v:62-73
		uint8_t old_phase = phase;
		phase += rate;
		if (rate_late) {
			rate = rate_next;
			rate_late = false;
		}
		fs.start = (old_phase & 0x80) != (phase & 0x80);
		fs.state = F_IDLE;
		fs.x = FX_START;
		fetch_run(&fs, 0);
	}
}

// ─── Debugger accessors ─────────────────────────────────────────────────────

void
pcm_debug_get_state(struct pcm_debug_state *out)
{
	if (out == NULL) {
		return;
	}
	struct fetch f = fs;
	fetch_run(&f, FX_END);
	out->ctrl         = ctrl;
	out->rate         = pcm_read_rate();
	out->fifo_cnt     = f.cnt;
	out->fifo_rdidx   = f.rdidx;
	out->fifo_wridx   = fifo_wridx;
	out->fifo_size    = (unsigned)sizeof(fifo);
	out->cur_l        = f.cur_l;
	out->cur_r        = f.cur_r;
	out->phase        = phase;
	out->almost_empty = f.cnt < 1024;
}

unsigned
pcm_debug_peek_fifo(uint8_t *dest, unsigned offset, unsigned len)
{
	struct fetch f = fs;
	fetch_run(&f, FX_END);
	if (dest == NULL || offset >= f.cnt) {
		return 0;
	}
	unsigned avail = f.cnt - offset;
	if (len > avail) {
		len = avail;
	}
	for (unsigned i = 0; i < len; i++) {
		dest[i] = fifo[(f.rdidx + offset + i) % sizeof(fifo)];
	}
	return len;
}

unsigned
pcm_debug_scope_read(int side, int16_t *dest, unsigned max_samples)
{
	scope_armed = PCM_SCOPE_ARM_SAMPLES; // (re)arm: the debugger is watching

	if (side < 0 || side >= PCM_SCOPE_STREAMS || dest == NULL || max_samples == 0) {
		return 0;
	}

	unsigned n = (max_samples > PCM_SCOPE_SAMPLES) ? PCM_SCOPE_SAMPLES : max_samples;
	unsigned start = (scope_wridx + PCM_SCOPE_SAMPLES - n) & (PCM_SCOPE_SAMPLES - 1);
	for (unsigned i = 0; i < n; i++) {
		dest[i] = scope_buf[side][(start + i) & (PCM_SCOPE_SAMPLES - 1)];
	}
	return n;
}

unsigned
pcm_debug_scope_predict(int16_t *dest_l, int16_t *dest_r, unsigned num_samples)
{
	if (dest_l == NULL || dest_r == NULL || num_samples == 0) {
		return 0;
	}
	unsigned n = (num_samples > PCM_SCOPE_SAMPLES) ? PCM_SCOPE_SAMPLES : num_samples;

	// Everything pcm_render() mutates, saved so the projection leaves no trace.
	// ctrl and the FIFO's contents are only touched by register writes.
	const struct fetch saved_fs    = fs;
	const uint8_t      saved_phase = phase;
	const uint8_t      saved_rate  = rate;
	const bool         saved_late  = rate_late;
	const unsigned     saved_armed = scope_armed;
	scope_armed = 0; // keep the projection out of the live capture ring

	// Render through the real path in chunks, so the waveform and the FIFO
	// drain order match live playback exactly.
	int16_t chunk[128 * 2];
	unsigned done = 0;
	while (done < n) {
		unsigned want = n - done;
		if (want > 128) {
			want = 128;
		}
		pcm_render(chunk, want);
		for (unsigned i = 0; i < want; i++) {
			dest_l[done + i] = chunk[i * 2];
			dest_r[done + i] = chunk[i * 2 + 1];
		}
		done += want;
	}

	fs          = saved_fs;
	phase       = saved_phase;
	rate        = saved_rate;
	rate_late   = saved_late;
	scope_armed = saved_armed;
	return n;
}

// ─── Save states ─────────────────────────────────────────────────────────────
//
// The FIFO and its pointers, the control and rate registers, the current output
// sample and the rate accumulator; from version 2, the fetch in progress and a
// rate write held for the next render. The scope capture is the debugger's. The
// byte after the rate is reserved: it held a loop flag, and keeping it lets
// existing states load.

void
pcm_state_save(ss_writer *w)
{
	ss_begin(w, "PCM ", 2);
	ss_put(w, fifo, sizeof fifo);
	ss_put_u32(w, fifo_wridx);
	ss_put_u32(w, fs.rdidx);
	ss_put_u32(w, fs.cnt);
	ss_put_u8(w, ctrl);
	ss_put_u8(w, rate);
	ss_put_u8(w, 0); // reserved
	ss_put_u16(w, (uint16_t)fs.cur_l);
	ss_put_u16(w, (uint16_t)fs.cur_r);
	ss_put_u8(w, phase);
	ss_put_u8(w, fs.state);
	ss_put_u8(w, (uint8_t)fs.x);
	ss_put_bool(w, fs.start);
	ss_put_u8(w, fs.rd);
	ss_put_u16(w, fs.l);
	ss_put_u16(w, fs.r);
	ss_put_u8(w, fs.late_n);
	ss_put_u8(w, (uint8_t)fs.late[0]);
	ss_put_u8(w, (uint8_t)fs.late[1]);
	ss_put_bool(w, rate_late);
	ss_put_u8(w, rate_next);
	ss_end(w);
}

void
pcm_state_load(ss_reader *r)
{
	const int version = ss_open(r, "PCM ");
	memset(&fs, 0, sizeof fs);
	ss_get(r, fifo, sizeof fifo);
	fifo_wridx = ss_get_u32(r) % PCM_FIFO_SIZE;
	fs.rdidx   = ss_get_u32(r) % PCM_FIFO_SIZE;
	fs.cnt     = ss_get_u32(r);
	ctrl       = ss_get_u8(r);
	rate       = ss_get_u8(r);
	(void)ss_get_u8(r); // reserved
	fs.cur_l   = (int16_t)ss_get_u16(r);
	fs.cur_r   = (int16_t)ss_get_u16(r);
	phase      = ss_get_u8(r);
	// Version 1 fetched a render's bytes all at once.
	fs.x      = FX_END;
	rate_late = false;
	rate_next = 0;
	if (version >= 2) {
		fs.state  = ss_get_u8(r);
		fs.x      = (int8_t)ss_get_u8(r);
		fs.start  = ss_get_bool(r);
		fs.rd     = ss_get_u8(r);
		fs.l      = ss_get_u16(r);
		fs.r      = ss_get_u16(r);
		fs.late_n = ss_get_u8(r);
		fs.late[0] = (int8_t)ss_get_u8(r);
		fs.late[1] = (int8_t)ss_get_u8(r);
		rate_late = ss_get_bool(r);
		rate_next = ss_get_u8(r);
		if (fs.state > F_DONE || fs.late_n > 2 || fs.x < FX_START || fs.x > FX_END) {
			r->failed = true;
		}
	}
	if (fs.cnt >= PCM_FIFO_SIZE) {
		r->failed = true;
	}
	ss_close(r);
}
