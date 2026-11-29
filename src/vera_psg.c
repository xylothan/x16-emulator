// Commander X16 Emulator
// Copyright (c) 2020 Frank van den Hoef
// All rights reserved. License: 2-clause BSD

#include "vera_psg.h"
#include "savestate.h"

#include <stdbool.h>
#include <string.h>

enum waveform {
	WF_PULSE = 0,
	WF_SAWTOOTH,
	WF_TRIANGLE,
	WF_NOISE,
};

struct channel {
	uint16_t freq;
	uint16_t volume;
	bool     left, right;
	uint8_t  pw;
	uint8_t  waveform;

	uint16_t noiseval;
	uint32_t phase;

	// Debug-only mirrors, maintained by render(). Cheap enough (two compares
	// and a store per voice per sample) to keep unconditional, which lets the
	// debugger show live levels without arming the scope capture.
	int16_t  last_sample;
	uint16_t peak;
};

static struct channel channels[16];

// Raw register bytes exactly as written, for the debugger's register view.
static uint8_t reg_shadow[PSG_NUM_REGS];

static uint16_t volume_lut[64] = {
	  0,                                           4,   8,  12,
	 16,  17,  18,  20,  21,  22,  23,  25,  26,  28,  30,  31,
	 33,  35,  37,  40,  42,  45,  47,  50,  53,  56,  60,  63,
	 67,  71,  75,  80,  85,  90,  95, 101, 107, 113, 120, 127,
	135, 143, 151, 160, 170, 180, 191, 202, 214, 227, 241, 255,
	270, 286, 303, 321, 341, 361, 382, 405, 429, 455, 482, 511
};

static uint16_t noise_state;

// A render's scan reads byte b of voice c at clock 6c + b - 2 from its
// next_sample (psg.v:203-233), and the render is computed at the next one.
// A byte written after the scan read it is held at the value read, for the
// render in progress (held[0]) and, for a byte read before next_sample,
// the one after (held[1]).
static uint8_t  held[2][PSG_NUM_REGS];
static uint64_t held_mask[2];

// A state from before this rendered a sample ahead: its sum, for the next
// render to give.
static bool    ahead;
static int16_t dac_l, dac_r;
static int16_t dac_hl, dac_hr; // the host mix, without muted voices

// Debugger mute: one bit per voice. A muted voice still runs exactly as before
// (phase, noise latch, level meter, its own scope trace) and stays in the mix
// the machine holds, which save states carry; it is only left out of the
// separate host mix. Not part of the machine: psg_reset() leaves these alone
// and save states do not carry them.
static uint16_t mute_mask;                     // the debugger UI's own selection
static uint16_t owner_mute[VOICE_MUTE_OWNERS]; // each debug client's
static uint16_t effective_mute;                // all of them ORed

// Debugger oscilloscope capture. One shared write index keeps every stream
// time-aligned. `scope_armed` counts down in render() and is refreshed by
// psg_debug_scope_read(), so capture stops by itself once the debugger stops
// looking (see vera_psg.h).
#define PSG_SCOPE_ARM_SAMPLES 24576 // ~0.5 s at 48828 Hz

static int16_t  scope_buf[PSG_SCOPE_STREAMS][PSG_SCOPE_SAMPLES];
static unsigned scope_wridx;
static unsigned scope_armed;

void
psg_reset(void)
{
	memset(channels, 0, sizeof(channels));
	memset(reg_shadow, 0, sizeof(reg_shadow));
	memset(scope_buf, 0, sizeof(scope_buf));
	scope_wridx = 0;
	noise_state = 1;
	memset(held, 0, sizeof(held));
	held_mask[0] = held_mask[1] = 0;
	ahead = false;
	dac_l = dac_r = dac_hl = dac_hr = 0;
}

void
psg_writereg(uint8_t reg, uint8_t val)
{
	psg_writereg_at(reg, val, PSG_WRITE_BETWEEN_SCANS);
}

void
psg_writereg_at(uint8_t reg, uint8_t val, unsigned clocks)
{
	reg &= 0x3f;

	const int read = 6 * (reg / 4) + (reg & 3) - 2;
	const uint64_t bit = (uint64_t)1 << reg;
	for (int k = 0; k < 2; k++) {
		if (clocks && (int)clocks > read + 512 * k && !(held_mask[k] & bit)) {
			held[k][reg] = reg_shadow[reg];
			held_mask[k] |= bit;
		}
	}

	reg_shadow[reg] = val;

	int ch  = reg / 4;
	int idx = reg & 3;

	switch (idx) {
		case 0: channels[ch].freq = (channels[ch].freq & 0xFF00) | val; break;
		case 1: channels[ch].freq = (channels[ch].freq & 0x00FF) | (val << 8); break;
		case 2: {
			channels[ch].right  = (val & 0x80) != 0;
			channels[ch].left   = (val & 0x40) != 0;
			channels[ch].volume = volume_lut[val & 0x3F];
			break;
		}
		case 3: {
			channels[ch].pw       = val & 0x3F;
			channels[ch].waveform = val >> 6;
			break;
		}
	}
}

// VERA 49.0.6 bitstream: the noise LFSR (psg.v:128) steps once per sample, so
// every voice that wraps in a sample latches the same bits. A render is
// computed a sample late, before its step.
static void
step_noise(void)
{
	noise_state = (noise_state << 1) | (((noise_state >> 1) ^ (noise_state >> 2) ^ (noise_state >> 4) ^ (noise_state >> 15)) & 1);
}

// The next render's scan has read nothing yet but what a write just before
// its next_sample held.
static void
next_scan(void)
{
	memcpy(held[0], held[1], sizeof(held[0]));
	held_mask[0] = held_mask[1];
	held_mask[1] = 0;
}

static void
render(int16_t *left, int16_t *right, int16_t *host_left, int16_t *host_right)
{
	if (ahead) {
		*left  = dac_l;
		*right = dac_r;
		*host_left  = dac_hl;
		*host_right = dac_hr;
		ahead = false;
		step_noise();
		next_scan();
		return;
	}

	int16_t l = 0;
	int16_t r = 0;
	int16_t hl = 0;
	int16_t hr = 0;

	const bool capture = scope_armed > 0;

	for (int i = 0; i < 16; i++) {
		struct channel *ch = &channels[i];

		// The bytes as the scan read them.
		uint8_t b[4];
		for (int k = 0; k < 4; k++) {
			const int reg = 4 * i + k;
			b[k] = (held_mask[0] >> reg & 1) ? held[0][reg] : reg_shadow[reg];
		}
		const uint32_t freq     = b[0] | (b[1] << 8);
		const bool     ch_right = (b[2] & 0x80) != 0;
		const bool     ch_left  = (b[2] & 0x40) != 0;
		const uint16_t volume   = volume_lut[b[2] & 0x3F];
		const uint8_t  pw       = b[3] & 0x3F;
		const uint8_t  waveform = b[3] >> 6;

		// psg.v:146-168: the signal is formed from the phase and noise as they
		// were before this sample's update.
		uint32_t v = 0;
		switch (waveform) {
			case WF_PULSE: v = ((ch->phase >> 10) > pw) ? 0 : 0x3F; break;
			case WF_SAWTOOTH: v = (ch->phase >> 11) ^ ((pw ^ 0x3f) & 0x3f); break;
			case WF_TRIANGLE: v = ((ch->phase & 0x10000) ? (~(ch->phase >> 10) & 0x3F) : ((ch->phase >> 10) & 0x3F)) ^ ((pw ^ 0x3f) & 0x3f); break;
			case WF_NOISE: v = ch->noiseval; break;
		}

		uint32_t new_phase = (ch_left || ch_right) ? ((ch->phase + freq) & 0x1FFFF) : 0;
		if ((ch->phase & 0x10000) && !(new_phase & 0x10000)) {
			ch->noiseval = (noise_state >> 1) & 0x3F;
		}
		ch->phase = new_phase;
		int16_t sv = (v ^ 0x20);
		if (sv & 0x20) {
			sv |= 0xFFC0;
		}

		int16_t val = sv * volume;

		ch->last_sample = val;
		uint16_t mag = (uint16_t)(val < 0 ? -val : val);
		if (mag > ch->peak) {
			ch->peak = mag;
		}
		if (capture) {
			scope_buf[i][scope_wridx] = val;
		}

		if (ch_left) {
			l += val >> 3;
		}
		if (ch_right) {
			r += val >> 3;
		}
		if (effective_mute & (1u << i)) {
			continue;
		}
		if (ch_left) {
			hl += val >> 3;
		}
		if (ch_right) {
			hr += val >> 3;
		}
	}

	step_noise();

	next_scan();

	// psg.v:211-215, audio.v:94-104: the DAC takes this sum at the next
	// next_sample, when the render is computed.
	*left  = l;
	*right = r;
	*host_left  = hl;
	*host_right = hr;

	if (capture) {
		scope_buf[PSG_SCOPE_MIX_L][scope_wridx] = hl;
		scope_buf[PSG_SCOPE_MIX_R][scope_wridx] = hr;
		scope_wridx = (scope_wridx + 1) & (PSG_SCOPE_SAMPLES - 1);
		scope_armed--;
	}
}

void
psg_render_split(int16_t *buf, int16_t *host_buf, unsigned num_samples)
{
	while (num_samples--) {
		int16_t host_l, host_r;
		render(&buf[0], &buf[1], &host_l, &host_r);
		buf += 2;
		if (host_buf) {
			host_buf[0] = host_l;
			host_buf[1] = host_r;
			host_buf += 2;
		}
	}
}

void
psg_render(int16_t *buf, unsigned num_samples)
{
	psg_render_split(buf, NULL, num_samples);
}

// ─── Debugger accessors ─────────────────────────────────────────────────────

bool
psg_debug_peek_channel(int ch, struct psg_debug_channel *out)
{
	if (ch < 0 || ch >= PSG_NUM_CHANNELS || out == NULL) {
		return false;
	}
	const struct channel *c = &channels[ch];

	out->freq        = c->freq;
	out->vol_raw     = reg_shadow[ch * 4 + 2] & 0x3F;
	out->vol_lut     = c->volume;
	out->left        = c->left;
	out->right       = c->right;
	out->pw          = c->pw;
	out->waveform    = c->waveform;
	out->phase       = c->phase;
	out->noiseval    = c->noiseval;
	out->last_sample = c->last_sample;
	out->peak        = c->peak;
	return true;
}

bool
psg_debug_get_channel(int ch, struct psg_debug_channel *out)
{
	if (!psg_debug_peek_channel(ch, out)) {
		return false;
	}
	channels[ch].peak = 0; // peak-since-last-read, so a level meter decays naturally
	return true;
}

uint8_t
psg_debug_get_reg(uint8_t reg)
{
	return reg_shadow[reg & 0x3F];
}

uint16_t
psg_debug_get_noise_state(void)
{
	return noise_state;
}

static void
update_effective_mute(void)
{
	effective_mute = mute_mask | psg_debug_get_client_mute_mask();
}

void
psg_debug_set_mute_mask(uint16_t mask)
{
	mute_mask = mask;
	update_effective_mute();
}

uint16_t
psg_debug_get_mute_mask(void)
{
	return mute_mask;
}

void
psg_debug_set_owner_mute_mask(voice_mute_owner_t owner, uint16_t mask)
{
	if ((int)owner < 0 || owner >= VOICE_MUTE_OWNERS) {
		return;
	}
	owner_mute[owner] = mask;
	update_effective_mute();
}

uint16_t
psg_debug_get_owner_mute_mask(voice_mute_owner_t owner)
{
	return ((int)owner < 0 || owner >= VOICE_MUTE_OWNERS) ? 0 : owner_mute[owner];
}

uint16_t
psg_debug_get_client_mute_mask(void)
{
	uint16_t mask = 0;
	for (int i = 0; i < VOICE_MUTE_OWNERS; i++) {
		mask |= owner_mute[i];
	}
	return mask;
}

uint16_t
psg_debug_get_effective_mute_mask(void)
{
	return effective_mute;
}

unsigned
psg_debug_scope_read(int ch, int16_t *dest, unsigned max_samples)
{
	// Always (re)arm first: an out-of-range stream still means "the debugger is
	// watching", and the caller may legitimately probe streams in any order.
	scope_armed = PSG_SCOPE_ARM_SAMPLES;

	if (ch < 0 || ch >= PSG_SCOPE_STREAMS || dest == NULL || max_samples == 0) {
		return 0;
	}

	unsigned n = (max_samples > PSG_SCOPE_SAMPLES) ? PSG_SCOPE_SAMPLES : max_samples;
	unsigned start = (scope_wridx + PSG_SCOPE_SAMPLES - n) & (PSG_SCOPE_SAMPLES - 1);
	for (unsigned i = 0; i < n; i++) {
		dest[i] = scope_buf[ch][(start + i) & (PSG_SCOPE_SAMPLES - 1)];
	}
	return n;
}

unsigned
psg_debug_scope_predict(int16_t (*dest)[PSG_SCOPE_SAMPLES], unsigned num_samples)
{
	if (dest == NULL || num_samples == 0) {
		return 0;
	}
	unsigned n = (num_samples > PSG_SCOPE_SAMPLES) ? PSG_SCOPE_SAMPLES : num_samples;

	// Drive the real renderer over a saved-and-restored copy of the state. Going
	// through render() rather than reimplementing the waveform maths is the whole
	// point: the projection can never disagree with what the voices would emit.
	//
	// render() writes last_sample for every voice on every sample, so the
	// per-voice traces come out of that and the mix comes out of its return
	// values. Capture is forced off so this never lands in the live scope ring.
	struct channel saved_channels[16];
	memcpy(saved_channels, channels, sizeof(channels));
	const uint16_t saved_noise = noise_state;
	const int16_t saved_dac[4] = { dac_l, dac_r, dac_hl, dac_hr };
	const bool saved_ahead = ahead;
	uint8_t saved_held[2][PSG_NUM_REGS];
	memcpy(saved_held, held, sizeof(held));
	const uint64_t saved_mask[2] = { held_mask[0], held_mask[1] };
	const unsigned saved_armed = scope_armed;
	scope_armed = 0;

	for (unsigned i = 0; i < n; i++) {
		int16_t l = 0, r = 0, hl = 0, hr = 0;
		render(&l, &r, &hl, &hr);
		for (int c = 0; c < PSG_NUM_CHANNELS; c++) {
			dest[c][i] = channels[c].last_sample;
		}
		dest[PSG_SCOPE_MIX_L][i] = hl;
		dest[PSG_SCOPE_MIX_R][i] = hr;
	}

	memcpy(channels, saved_channels, sizeof(channels));
	noise_state = saved_noise;
	dac_l  = saved_dac[0];
	dac_r  = saved_dac[1];
	dac_hl = saved_dac[2];
	dac_hr = saved_dac[3];
	ahead = saved_ahead;
	memcpy(held, saved_held, sizeof(held));
	held_mask[0] = saved_mask[0];
	held_mask[1] = saved_mask[1];
	scope_armed = saved_armed;
	return n;
}

// ─── Save states ─────────────────────────────────────────────────────────────
//
// Each voice's registers and oscillator, the shared noise generator, the
// register shadow and the bytes held for the scan. The debug mirrors (last sample, peak) and the scope capture
// belong to the debugger and are left as they are.

void
psg_state_save(ss_writer *w)
{
	ss_begin(w, "PSG ", 3);
	for (int i = 0; i < 16; i++) {
		const struct channel *ch = &channels[i];
		ss_put_u16(w, ch->freq);
		ss_put_u16(w, ch->volume);
		ss_put_bool(w, ch->left);
		ss_put_bool(w, ch->right);
		ss_put_u8(w, ch->pw);
		ss_put_u8(w, ch->waveform);
		ss_put_u16(w, ch->noiseval);
		ss_put_u32(w, ch->phase);
	}
	ss_put(w, reg_shadow, sizeof reg_shadow);
	ss_put_u16(w, noise_state);
	ss_put_u16(w, (uint16_t)dac_l);
	ss_put_u16(w, (uint16_t)dac_r);
	ss_put_bool(w, ahead);
	for (int k = 0; k < 2; k++) {
		ss_put_u32(w, (uint32_t)held_mask[k]);
		ss_put_u32(w, (uint32_t)(held_mask[k] >> 32));
		ss_put(w, held[k], sizeof held[k]);
	}
	ss_end(w);
}

void
psg_state_load(ss_reader *r)
{
	const int version = ss_open(r, "PSG ");
	for (int i = 0; i < 16; i++) {
		struct channel *ch = &channels[i];
		ch->freq     = ss_get_u16(r);
		ch->volume   = ss_get_u16(r);
		ch->left     = ss_get_bool(r);
		ch->right    = ss_get_bool(r);
		ch->pw       = ss_get_u8(r);
		ch->waveform = ss_get_u8(r);
		ch->noiseval = ss_get_u16(r);
		ch->phase    = ss_get_u32(r);
	}
	ss_get(r, reg_shadow, sizeof reg_shadow);
	noise_state = ss_get_u16(r);
	// Version 1 has no DAC sum; the first sample after loading is silent.
	dac_l = version >= 2 ? (int16_t)ss_get_u16(r) : 0;
	dac_r = version >= 2 ? (int16_t)ss_get_u16(r) : 0;
	dac_hl = dac_l;
	dac_hr = dac_r;
	// Before version 3 the last render was computed at its own next_sample:
	// the next gives its sum, and nothing is held.
	ahead = version >= 3 ? ss_get_bool(r) : true;
	for (int k = 0; k < 2; k++) {
		held_mask[k] = 0;
		memset(held[k], 0, sizeof held[k]);
		if (version >= 3) {
			const uint64_t lo = ss_get_u32(r);
			held_mask[k] = lo | ((uint64_t)ss_get_u32(r) << 32);
			ss_get(r, held[k], sizeof held[k]);
		}
	}
	ss_close(r);
}
