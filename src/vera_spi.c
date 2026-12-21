// Commander X16 Emulator
// Copyright (c) 2019 Michael Steil
// All rights reserved. License: 2-clause BSD

#include <stdio.h>
#include <stdbool.h>
#include "sdcard.h"
#include "savestate.h"
#include "vera_spi.h"

#define SPI_CLOCK_RATE_MHZ 12.5f

// Slow mode toggles SCK only when a 5-bit divider wraps (spictrl.v:30-38): a
// byte's 16 edges take 512 clocks at 25 MHz, 20.48 us, which is 256 at the
// rate above.
#define SPI_SLOW_DONE 256.0f

bool ss;
bool busy;
bool autotx;
bool slow;
uint8_t sending_byte, received_byte;
float outcounter;

void
vera_spi_init()
{
	ss = false;
	busy = false;
	autotx = false;
	slow = false;
	received_byte = 0xff;
}

void
vera_spi_step(int mhz, int clocks)
{
	if (busy) {
		outcounter += (float)clocks * SPI_CLOCK_RATE_MHZ / (float)mhz;
		// A value of 9 here is closer to reality, but hardware can take slightly
		// longer depending on clock alignment. 10 should be safe and won't
		// succeed in emulation while failing on hardware.
		if (outcounter >= (slow ? SPI_SLOW_DONE : 10.0f)) {
			busy = false;
			// With no device selected nothing drives MISO, which floats high.
			if (ss && sdcard_attached) {
				received_byte = sdcard_handle(sending_byte);
			} else {
				received_byte = 0xff;
			}
		}
	}
}

uint8_t
vera_spi_read(uint8_t reg)
{
	switch (reg) {
		case 0:
			// top.v:469-471: an autotx read starts a transfer, selected or not.
			if (autotx && !busy) {
				// autotx mode will automatically send $FF after each read
				sending_byte = 0xff;
				busy = true;
				outcounter = 0;
			}
			return received_byte;
		case 1:
			return busy << 7 | autotx << 2 | slow << 1 | ss;
	}
	return 0;
}

// The same registers, without the side effect. Reading $9F3E normally starts
// the next autotx transfer; a debugger showing memory must be able to look at
// it without taking a byte out of the transfer the machine is in the middle of.
uint8_t
vera_spi_peek(uint8_t reg)
{
	switch (reg) {
		case 0:
			return received_byte;
		case 1:
			return busy << 7 | autotx << 2 | slow << 1 | ss;
	}
	return 0;
}

void
vera_spi_write(uint8_t reg, uint8_t value)
{
	switch (reg) {
		case 0:
			// top.v:459-460: a write starts a transfer, selected or not.
			if (!busy) {
				sending_byte = value;
				busy = true;
				outcounter = 0;
			}
			break;
		case 1:
			if (ss != (value & 1)) {
				ss = value & 1;
				if (ss) {
					sdcard_select(ss);
				}
			}
			autotx = !!(value & 4);
			slow = !!(value & 2);
			break;
	}
}

// Side-effect-free snapshot of SPI state for the ImGui debugger.
void
vera_spi_debug_get_state(vera_spi_debug_state_t *out)
{
	out->ss            = ss;
	out->busy          = busy;
	out->autotx        = autotx;
	out->slow          = slow;
	out->sending_byte  = sending_byte;
	out->received_byte = received_byte;
	out->outcounter    = outcounter;
}

// ─── Save states ─────────────────────────────────────────────────────────────

void
vera_spi_state_save(ss_writer *w)
{
	ss_begin(w, "SPI ", 2);
	ss_put_bool(w, ss);
	ss_put_bool(w, busy);
	ss_put_bool(w, autotx);
	ss_put_u8(w, sending_byte);
	ss_put_u8(w, received_byte);
	ss_put_f32(w, outcounter);
	ss_put_bool(w, slow);
	ss_end(w);
}

void
vera_spi_state_load(ss_reader *r)
{
	const int version = ss_open(r, "SPI ");
	ss          = ss_get_bool(r);
	busy        = ss_get_bool(r);
	autotx      = ss_get_bool(r);
	sending_byte  = ss_get_u8(r);
	received_byte = ss_get_u8(r);
	outcounter  = ss_get_f32(r);
	slow        = version >= 2 ? ss_get_bool(r) : false;
	ss_close(r);
}
