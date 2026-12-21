// Commander X16 Emulator
// Copyright (c) 2019 Michael Steil
// All rights reserved. License: 2-clause BSD

#include "via.h"
#include "savestate.h"
#include "i2c.h"
#include "memory.h"
#include "serial.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
//XXX
#include "glue.h"
#include "joystick.h"

// Timers, after W65C22S datasheet Figures 2-3 and 2-4. A count is what the
// counter holds during a cycle; via_step() moves it across cycle ends. Writing
// T1C-H or T2C-H loads N, which the counter holds through the next cycle as
// well. After 0 comes FFFF, when the flag sets (IRQB falls N+1.5 cycles after
// the write); T1 then reloads its latch, so a free-running period is N+2, and
// T2 counts on.
//
// With ACR bit 5 set, T2 counts falls on PB6 instead (2.10): a fall seen in a
// cycle counts as that cycle ends, unless T2C-H was written in it. The flag
// sets as the cycle after a fall that takes the count to 0 ends.
typedef struct {
	unsigned timer_count[2];
	uint8_t registers[15];
	bool timer1_m1;          // T1 holds FFFF after 0: the next cycle reloads
	bool timer_running[2];   // the timer sets its flag at the next time-out
	bool timer_loaded[2];    // written this cycle: the cycle ends without a decrement
	bool pb6;                // PB6's level from outside the VIA
	bool pb6_fell;           // PB6 fell in the cycle in progress
	bool t2_zero;            // a PB6 fall took T2 to 0: the flag sets as the next cycle ends
	bool pb7_output;
	unsigned consumed;       // cycles stepped since the main loop last stepped
	bool irq_pen;            // the IRQ flag at the end of the last step's penultimate cycle
	// Pins, after the W65C22 datasheet (WDC): Table 2-5, Figures 4-3 to 4-7.
	// Every W65C22S pin has a bus holder (5.3), so a port pin nothing drives
	// keeps its last level.
	uint8_t pa_pins, pb_pins; // port pin levels
	bool ca1, ca2, cb1, cb2;  // control pin input levels
	uint8_t ira, irb;         // input registers, while latching holds them
	bool ca2_hs, cb2_hs;      // handshake output low until CA1 or CB1 is active
	uint8_t ca2_pulse, cb2_pulse; // cycle ends a pulse output has left low
	// Shift register, after the W65C22 datasheet (WDC) 2.11 to 2.13 and
	// Figures 2-6 to 2-12. ACR bits 4-2 select the mode.
	uint8_t sr_count;         // CB1 rises since the SR access that started the count
	bool sr_counting;         // an SR access started a count of eight that has not ended
	bool sr_cb1;              // the CB1 shift clock the internal modes drive
	bool sr_cb2;              // the CB2 data out: SR7 when last put there
	bool sr_shift;            // CB1 rose: the next cycle shifts as it ends
	bool sr_out;              // CB1 fell: the next cycle puts SR7 onto CB2 as it ends
} via_t;

static via_t via[2];

// only internal logic is handled here, see via1/2 calls for external
// operations specific to each unit

static void
via_init(via_t *via)
{
	// timer latches, timer counters and SR are not cleared
	for (int i = 0; i < 4; i++) via->registers[i] = 0;
	for (int i = 11; i < 15; i++) via->registers[i] = 0;
	via->timer_running[0] = false;
	via->timer_running[1] = false;
	via->timer_loaded[0] = false;
	via->timer_loaded[1] = false;
	via->timer1_m1 = false;
	via->pb6_fell = false;
	via->t2_zero = false;
	via->consumed = 0;
	via->pb7_output = true;
	via->ca1 = via->ca2 = via->cb1 = via->cb2 = true;
	via->ca2_hs = via->cb2_hs = false;
	via->ca2_pulse = via->cb2_pulse = 0;
	via->sr_count = 0;
	via->sr_counting = false;
	via->sr_cb1 = true;
	via->sr_shift = via->sr_out = false;
}

static uint8_t
via_sr_mode(const via_t *via)
{
	return (via->registers[11] >> 2) & 7;
}

// Modes 001, 010, 100, 101 and 110 drive the shift clock out on CB1.
static bool
via_sr_drives_cb1(uint8_t mode)
{
	return mode != 0 && mode != 3 && mode != 7;
}

// Modes 001, 100 and 101 take the shift rate from T2's low byte.
static bool
via_sr_uses_t2(uint8_t mode)
{
	return mode == 1 || mode == 4 || mode == 5;
}

// Reading or writing the SR clears IFR2 and starts a count of eight CB1
// pulses; the modes that clock themselves shift for as long as it runs.
static void
via_sr_access(via_t *via)
{
	const uint8_t mode = via_sr_mode(via);
	via->registers[13] &= ~0x04;
	if (mode == 0) return;
	if (!via->sr_counting && mode != 4) via->sr_cb1 = true;
	via->sr_count = 0;
	via->sr_counting = true;
}

// A CB1 edge as the SR sees it. The eighth rise of a count sets IFR2, except
// in free-running mode 100.
static void
via_sr_clock(via_t *via, bool rise)
{
	if (!rise) {
		via->sr_out = (via_sr_mode(via) & 4) != 0;
		return;
	}
	via->sr_shift = true;
	if (via->sr_counting && ++via->sr_count == 8) {
		via->sr_counting = false;
		if (via_sr_mode(via) != 4) via->registers[13] |= 0x04;
	}
}

// The VIA drives the port pins DDR selects with OR.
static void
via_drive_ports(via_t *via)
{
	via->pa_pins = (via->pa_pins & ~via->registers[3]) | (via->registers[1] & via->registers[3]);
	via->pb_pins = (via->pb_pins & ~via->registers[2]) | (via->registers[0] & via->registers[2]);
}

// What IRA and IRB read for the input bits: the pins, or with latching on
// (ACR bits 0 and 1), the pins at the last active CA1 or CB1 transition.
static uint8_t
via_ira(const via_t *via)
{
	return (via->registers[11] & 0x01) ? via->ira : via->pa_pins;
}

static uint8_t
via_irb(const via_t *via)
{
	return (via->registers[11] & 0x02) ? via->irb : via->pb_pins;
}

// A CA2 or CB2 output mode (Table 2-5): 4 handshake, 5 pulse, 6 low, 7 high.
// Returns the level, or -1 for an input.
static int
via_c2_output(uint8_t mode, bool hs, uint8_t pulse)
{
	switch (mode) {
		case 4: return !hs;
		case 5: return pulse == 0;
		case 6: return 0;
		case 7: return 1;
		default: return -1;
	}
}

// An ORA or IRA access through register 1 (not 15): CA2 goes low, held until
// CA1 is active in handshake mode, for the next cycle in pulse mode
// (Figures 4-3 to 4-5). ORB writes do the same for CB2.
static void
via_ca2_handshake(via_t *via)
{
	via->ca2_hs = true;
	via->ca2_pulse = 2;
}

// A control pin's input level. CA1 and CB1 are active on the edge PCR bits 0
// and 4 select, CA2 and CB2 as inputs on the edge bits 2 and 6 select.
static void
via_control_input(via_t *via, int pin, bool level)
{
	const uint8_t pcr = via->registers[12];
	switch (pin) {
		case VIA_PIN_CA1:
			if (level != via->ca1 && level == ((pcr & 0x01) != 0)) {
				via->registers[13] |= 0x02;
				via->ca2_hs = false;
				via->ira = via->pa_pins;
			}
			via->ca1 = level;
			break;
		case VIA_PIN_CA2:
			if (level != via->ca2 && !(pcr & 0x08) && level == ((pcr & 0x04) != 0)) {
				via->registers[13] |= 0x01;
			}
			via->ca2 = level;
			break;
		case VIA_PIN_CB1: {
			// While the SR drives CB1, nothing outside is heard on it.
			const uint8_t mode = via_sr_mode(via);
			if (level != via->cb1 && !via_sr_drives_cb1(mode)) {
				if (level == ((pcr & 0x10) != 0)) {
					via->registers[13] |= 0x10;
					via->cb2_hs = false;
					via->irb = via->pb_pins;
				}
				if (mode != 0) via_sr_clock(via, level);
			}
			via->cb1 = level;
			break;
		}
		case VIA_PIN_CB2:
			// Shifting out, the SR drives CB2.
			if (level != via->cb2 && !(pcr & 0x80) && via_sr_mode(via) < 4 && level == ((pcr & 0x40) != 0)) {
				via->registers[13] |= 0x08;
			}
			via->cb2 = level;
			break;
	}
}

// PB6's level from outside. A fall counts for T2 in pulse mode.
static void
via_pb6_input(via_t *via, bool level)
{
	if (via->pb6 && !level) via->pb6_fell = true;
	via->pb6 = level;
}

static void
via_clear_pra_irqs(via_t *via)
{
	via->registers[13] &= ~0x02;
	if ((via->registers[12] & 0b00001010) != 0b00000010) {
		via->registers[13] &= ~0x01;
	}
}

static void
via_clear_prb_irqs(via_t *via)
{
	via->registers[13] &= ~0x10;
	if ((via->registers[12] & 0b10100000) != 0b00100000) {
		via->registers[13] &= ~0x08;
	}
}

static uint8_t
via_read(via_t *via, uint8_t reg, bool debug)
{
	uint8_t ifr;
	bool    irq;
	switch (reg) {
		case 0: // IRB: ORB on the output bits (Table 2-2)
			if (!debug) via_clear_prb_irqs(via);
			return (via->registers[0] & via->registers[2]) | (via_irb(via) & ~via->registers[2]);
		case 1: // IRA
			if (!debug) {
				via_clear_pra_irqs(via);
				via_ca2_handshake(via);
			}
			// fall through
		case 15: // IRA, no handshake
			return (via->registers[1] & via->registers[3]) | (via_ira(via) & ~via->registers[3]);
		case 4: // T1L
			if (!debug) via->registers[13] &= ~0x40;
			return (uint8_t)(via->timer_count[0] & 0xff);
		case 5: // T1H
			return (uint8_t)(via->timer_count[0] >> 8);
		case 8: // T2L
			if (!debug) via->registers[13] &= ~0x20;
			return (uint8_t)(via->timer_count[1] & 0xff);
		case 9: // T2H
			return (uint8_t)(via->timer_count[1] >> 8);
		case 10: // SR
			if (!debug) via_sr_access(via);
			return via->registers[10];
		case 13: // IFR
			ifr = via->registers[13];
			irq = (ifr & via->registers[14]) != 0;
			return ((uint8_t)irq << 7) | ifr;
		case 14: // IER
			return via->registers[14] | 0x80;
		default:
			return via->registers[reg];
	}
}

static void
via_write(via_t *via, uint8_t reg, uint8_t value)
{
	switch (reg) {
		case 0: // ORB
			via_clear_prb_irqs(via);
			via->cb2_hs = true;
			via->cb2_pulse = 2;
			via->registers[0] = value;
			via_drive_ports(via);
			break;
		case 1: // ORA
			via_clear_pra_irqs(via);
			via_ca2_handshake(via);
			// fall through
		case 15: // ORA, no handshake
			via->registers[1] = value;
			via_drive_ports(via);
			break;
		case 2: // DDRB
		case 3: // DDRA
			via->registers[reg] = value;
			via_drive_ports(via);
			break;
		case 4: // T1L
			via->registers[6] = value;
			break;
		case 5: // T1H
		case 7: // T1LH
			via->registers[13] &= ~0x40;
			via->registers[7] = value;
			if (reg == 5) {
				via->timer_count[0] = ((unsigned)value << 8) | via->registers[6];
				via->timer_running[0] = true;
				via->timer_loaded[0] = true;
				via->timer1_m1 = false;
				via->pb7_output = false;
			}
			break;
		case 9: // T2H
			via->registers[13] &= ~0x20;
			via->t2_zero = false;
			via->timer_count[1] = ((unsigned)value << 8) | via->registers[8];
			via->timer_running[1] = true;
			via->timer_loaded[1] = true;
			break;
		case 10: // SR: its new bit 7 goes straight onto CB2
			via_sr_access(via);
			via->registers[10] = value;
			via->sr_cb2 = value >> 7;
			break;
		case 11: // ACR: latching starts from the pins as they are
			if (value & ~via->registers[11] & 0x01) via->ira = via->pa_pins;
			if (value & ~via->registers[11] & 0x02) via->irb = via->pb_pins;
			via->registers[11] = value;
			break;
		case 13: // IFR
			via->registers[13] &= ~(value & 0x7f);
			break;
		case 14: // IER
			if (value & 0x80) {
				via->registers[14] |= value & 0x7f;
			} else {
				via->registers[14] &= ~value & 0x7f;
			}
			break;
		default:
			via->registers[reg] = value;
	}
}

// The shift register a cycle at a time, with T2 when its low byte sets the
// rate. There T2L counts N to 0, then FF, then reloads N from the latch low
// byte, so the CB1 clock changes every N+2 cycles; T2H still counts each time
// T2L passes 0, and IFR5 still sets as the whole count does. With PHI2 the
// clock changes every cycle.
static void
via_sr_step(via_t *via, unsigned clocks, bool t2)
{
	const uint8_t mode = via_sr_mode(via);
	for (unsigned i = 0; i < clocks; i++) {
		// What a CB1 edge left to this cycle's end. Shifting in takes CB2 as it
		// is during the cycle; shifting out rotates SR7 into SR0.
		if (via->sr_shift) {
			const uint8_t sr = via->registers[10];
			via->sr_shift = false;
			if (mode != 0) via->registers[10] = (uint8_t)(sr << 1 | ((mode & 4) ? sr >> 7 : via->cb2));
		}
		if (via->sr_out) {
			via->sr_out = false;
			via->sr_cb2 = via->registers[10] >> 7;
		}
		bool tick = mode == 2 || mode == 6;
		if (t2) {
			const unsigned cnt = via->timer_count[1];
			tick = false;
			if (via->timer_loaded[1]) {
				via->timer_loaded[1] = false;
			} else if ((cnt & 0xff) == 0xff) {
				via->timer_count[1] = (cnt & 0xff00) | via->registers[8];
				tick = true;
			} else {
				if (cnt == 0 && via->timer_running[1]) {
					via->registers[13] |= 0x20;
					via->timer_running[1] = false;
				}
				via->timer_count[1] = (cnt - 1) & 0xffff;
			}
		}
		if (tick && (via->sr_counting || mode == 4)) {
			via->sr_cb1 = !via->sr_cb1;
			via_sr_clock(via, via->sr_cb1);
		}
		if (!t2 && !(tick && via->sr_counting) && !via->sr_shift && !via->sr_out) break;
	}
}

// The cycle after a PB6 fall took T2 to 0 ends: the flag sets, once per load.
static void
via_t2_zero(via_t *via, uint8_t *ifr)
{
	if (via->t2_zero && via->timer_running[1]) {
		*ifr |= 0x20;
		via->timer_running[1] = false;
	}
	via->t2_zero = false;
}

static void
via_step(via_t *via, unsigned clocks)
{
	const uint8_t acr = via->registers[11];
	uint8_t ifr = via->registers[13];

	// T1
	unsigned n = clocks;
	unsigned cnt = via->timer_count[0];
	if (n && via->timer_loaded[0]) {
		via->timer_loaded[0] = false;
		n--;
	}
	while (n) {
		if (via->timer1_m1) {
			const unsigned latch = ((unsigned)via->registers[7] << 8) | via->registers[6];
			via->timer1_m1 = false;
			cnt = latch;
			n--;
			// Once the flag is set or the one-shot spent, whole periods change
			// nothing but PB7's phase.
			const unsigned period = latch + 2;
			if (n >= period && (!via->timer_running[0] || (ifr & 0x40))) {
				const unsigned skip = n / period;
				if (via->timer_running[0] && (skip & 1)) {
					via->pb7_output ^= true;
				}
				n -= skip * period;
			}
			continue;
		}
		if (n <= cnt) {
			cnt -= n;
			break;
		}
		n -= cnt + 1;
		cnt = 0xffff;
		via->timer1_m1 = true;
		if (via->timer_running[0]) {
			ifr |= 0x40;
			via->pb7_output ^= true;
			if (!(acr & 0x40)) {
				via->timer_running[0] = false;
			}
		}
	}
	via->timer_count[0] = cnt;

	// T2, unless it clocks the SR
	const uint8_t mode = via_sr_mode(via);
	const bool t2_sr = !(acr & 0x20) && via_sr_uses_t2(mode);
	const bool fell = via->pb6_fell;
	if (clocks) via->pb6_fell = false;
	if (!t2_sr && clocks) {
		cnt = via->timer_count[1];
		n = clocks;
		via_t2_zero(via, &ifr);
		if (via->timer_loaded[1]) {
			via->timer_loaded[1] = false;
			n--;
		} else if ((acr & 0x20) && fell) {
			via->t2_zero = cnt == 1;
			cnt = (cnt - 1) & 0xffff;
		}
		if (clocks > 1) via_t2_zero(via, &ifr);
		if (!(acr & 0x20)) {
			if (n > cnt && via->timer_running[1]) {
				ifr |= 0x20;
				via->timer_running[1] = false;
			}
			cnt = (cnt - n) & 0xffff;
		}
		via->timer_count[1] = cnt;
	}

	via->ca2_pulse = (uint8_t)(clocks >= via->ca2_pulse ? 0 : via->ca2_pulse - clocks);
	via->cb2_pulse = (uint8_t)(clocks >= via->cb2_pulse ? 0 : via->cb2_pulse - clocks);

	via->registers[13] = ifr;

	if (t2_sr || ((mode == 2 || mode == 6) && via->sr_counting) || via->sr_shift || via->sr_out) {
		via_sr_step(via, clocks, t2_sr);
	}
}

// Bring a unit up to the cycle of an access, `offset` cycles after the main
// loop last stepped the devices.
static void
via_catch_up(via_t *via, unsigned offset)
{
	if (offset > via->consumed) {
		via_step(via, offset - via->consumed);
		via->consumed = offset;
	}
}

// The rest of the cycles since the main loop last stepped.
static void
via_step_rest(via_t *via, unsigned clocks)
{
	via_step(via, clocks > via->consumed ? clocks - via->consumed : 0);
	via->consumed = 0;
}

//
// VIA#1
//
// PA0: I2CDATA   I2C DATA
// PA1: I2CCLK    I2C CLK
// PA2: NESLATCH  NES LATCH (for all controllers)
// PA3: NESCLK    NES CLK   (for all controllers)
// PA4: NESDAT3   NES DATA  (controller 3)
// PA5: NESDAT2   NES DATA  (controller 2)
// PA6: NESDAT1   NES DATA  (controller 1)
// PA7: NESDAT0   NES DATA  (controller 0)
// PB0: -         Unused
// PB1: -         Unused
// PB2: -         Unused
// PB3: IECATTO   Serial ATN  out
// PB4: IECCLKO   Serial CLK  out
// PB5: IECDATAO  Serial DATA out
// PB6: IECCLKI   Serial CLK  in
// PB7: IECDATAI  Serial DATA in
// CA1: -         Unused
// CA2: -         Unused
// CB1: IECSRQ
// CB2: -         Unused

void
via1_init()
{
	via_init(&via[0]);
	i2c_port.clk_in = 1;
	serial_port.in.atn = 0;
	serial_port.in.clk = 0;
	serial_port.in.data = 0;
	serial_port.out.clk = 1;
	serial_port.out.data = 1;
	via[0].pb6 = serial_port_read_clk();
}

// PB6 is the IEC bus CLK line. The VIA moves it through PB4, a device on the
// bus between instructions.
void
via1_pb6_update()
{
	via_pb6_input(&via[0], serial_port_read_clk());
}

// DDR=0 (input)  -> take input bit
// DDR=1 (output) -> take output bit
// For now, just assume that I2C peripherals always drive all lines and VIA
// overrides them with their input values based on current DDR bits
static uint8_t
via1_pb(void)
{
	return
		(~via[0].registers[2] & (
			(serial_port_read_clk() << 6) |
			(serial_port_read_data() << 7)
		)) |
		(via[0].registers[2] & (
			(serial_port.in.atn << 3) |
			((!serial_port.in.clk) << 4) |
			((!serial_port.in.data) << 5)
		));
}

static uint8_t
via1_pa(void)
{
	return (~via[0].registers[3] & i2c_port.data_out) |					//I2C Data: PA0=1 if DDR bit is 0 (input) and data_out is 1; usage of data_out and data_in is a bit confusing...
		(via[0].registers[3] & i2c_port.data_in) |						//I2C Data: PA0=1 if DDR bit is 1 (output) and data_in is 1
		(~via[0].registers[3] & (i2c_scl_held() ? 0 : I2C_CLK_MASK)) |	//I2C Clock: PA1=1 if DDR bit is 0 (input), simulating an input pull-up, unless the SMC holds it
		(via[0].registers[3] & i2c_port.clk_in) |						//I2C Clock: PA1=1 if DDR bit is 1 (output) and clk_in is 1, simulating a pin driven by the VIA
		// The pad latch and clock read back as driven (hwtest HW7E $F0), and
		// high when released, as the I2C pins and the pads take them.
		((via[0].registers[1] | ~via[0].registers[3]) & (JOY_LATCH_MASK | JOY_CLK_MASK)) |
		Joystick_data;
}

uint8_t
via1_read(uint8_t reg, bool debug)
{
	// Nothing drives CA1 or CB1 (IECSRQ is not modelled), so with latching on
	// a port reads as it was when latching began.
	switch (reg) {
		case 0: // PB
			if (!debug) via_clear_prb_irqs(&via[0]);
			return (via[0].registers[11] & 2) ? via[0].irb : via1_pb();

		case 1: // PA
		case 15: // PA, no handshake
			// i2c_step() advances the bus state machine, so it has to sit behind
			// the debug check: reading $9F01 in a memory view shouldn't disturb
			// a transfer in progress. That bus talks to the SMC and the RTC.
			if (!debug) {
				i2c_step();
				if (reg == 1) {
					via_clear_pra_irqs(&via[0]);
					via_ca2_handshake(&via[0]);
				}
			}
			return (via[0].registers[11] & 1) ? via[0].ira : via1_pa();

		default:
			return via_read(&via[0], reg, debug);
	}
}

void
via1_write(uint8_t reg, uint8_t value)
{
	const uint8_t starts = reg == 11 ? value & ~via[0].registers[11] : 0;
	via_write(&via[0], reg, value);
	// Latching starts from the ports as they are.
	if (starts & 0x01) via[0].ira = via1_pa();
	if (starts & 0x02) via[0].irb = via1_pb();
	if (reg == 0 || reg == 2) {
		// PB
		const uint8_t pb = via[0].registers[0] | ~via[0].registers[2];
		serial_port.in.atn = (pb & SERIAL_ATNIN_MASK) != 0;
		serial_port.in.clk = (pb & SERIAL_CLOCKIN_MASK) == 0;
		serial_port.in.data = (pb & SERIAL_DATAIN_MASK) == 0;
		via1_pb6_update();

	} else if (reg == 1 || reg == 3 || reg == 15) {
		i2c_step();
		// PA
		const uint8_t pa = via[0].registers[1] | ~via[0].registers[3];
		i2c_port.data_in = pa & I2C_DATA_MASK;										//Sets data_in = 1 if the corresponding DDR bit is 0 (input), simulates a pull-up
		i2c_port.clk_in = (pa & I2C_CLK_MASK) >> 1;									//Sets clk_in = 1 if pin is an input, simulates a pull-up
		i2c_step();     // the edge at the cycle of this write
		// The pads see the pin level, as PA reads it back.
		joystick_set_latch(pa & JOY_LATCH_MASK);
		joystick_set_clock(pa & JOY_CLK_MASK);
	}
}

void
via1_step(unsigned clocks)
{
	via_step_rest(&via[0], clocks);
}

void
via1_catch_up(unsigned offset)
{
	via_catch_up(&via[0], offset);
}

bool
via1_irq()
{
	return (via[0].registers[13] & via[0].registers[14]) != 0;
}

// IRQB as the CPU's interrupt poll sees it for a step of `clocks` cycles, the
// step not yet run through via1_step(). IRQB falls half a cycle after the flag
// sets (W65C22S datasheet, Figure 2-3) and the CPU samples it as each cycle
// ends; the 65C02 decides in an instruction's penultimate cycle. So the flag
// counts if it was set by the end of the cycle two before the step's last
// (hwtest HW1 records $44 and $45: T1's interrupt is taken two cycles after
// the emulator otherwise took it). A one-cycle step (WAI) uses the flag kept
// from the step before.
bool
via1_irq_line(unsigned clocks)
{
	via_t *v = &via[0];
	bool line;
	if (clocks >= 2) {
		via_catch_up(v, clocks - 2);
		line = via1_irq();
		via_catch_up(v, clocks - 1);
	} else {
		line = v->irq_pen;
	}
	v->irq_pen = via1_irq();
	return line;
}

//
// VIA#2
//
// PA/PB: user port
// for now, just assume that all user ports are not connected
// and reads return output register (open bus behavior)

void
via2_init()
{
	via_init(&via[1]);
}

uint8_t
via2_read(uint8_t reg, bool debug)
{
	return via_read(&via[1], reg, debug);
}

void
via2_write(uint8_t reg, uint8_t value)
{
	via_write(&via[1], reg, value);
}

void
via2_step(unsigned clocks)
{
	via_step_rest(&via[1], clocks);
}

void
via2_catch_up(unsigned offset)
{
	via_catch_up(&via[1], offset);
}

bool
via2_irq()
{
	return (via[1].registers[13] & via[1].registers[14]) != 0;
}

void
via2_drive(int pin, uint8_t level)
{
	via_t *v = &via[1];
	switch (pin) {
		case VIA_PIN_PA: v->pa_pins = level; break;
		case VIA_PIN_PB:
			v->pb_pins = level;
			via_pb6_input(v, (level & 0x40) != 0);
			break;
		default: via_control_input(v, pin, level != 0); break;
	}
}

void
via2_pins(via_pins_t *out)
{
	const via_t *v   = &via[1];
	const uint8_t acr = v->registers[11];
	const uint8_t pcr = v->registers[12];
	out->ca2   = (int8_t)via_c2_output((pcr >> 1) & 7, v->ca2_hs, v->ca2_pulse);
	const uint8_t sr = via_sr_mode(v);
	// Between counts the shift clock rests high, except free-running.
	out->cb1   = via_sr_drives_cb1(sr) ? (int8_t)(v->sr_cb1 || (!v->sr_counting && sr != 4)) : -1;
	out->cb2   = (sr & 4) ? (int8_t)v->sr_cb2 : (int8_t)via_c2_output((pcr >> 5) & 7, v->cb2_hs, v->cb2_pulse);
	out->pa    = v->registers[1];
	out->pa_oe = v->registers[3];
	out->pb    = v->registers[0];
	out->pb_oe = v->registers[2];
	if ((acr & 0x80) && (out->pb_oe & 0x80)) {
		out->pb = (uint8_t)((out->pb & 0x7f) | (v->pb7_output << 7));
	}
}

// Side-effect-free snapshot of one VIA's state for the ImGui debugger.
// `which` is 0 for VIA1, 1 for VIA2.
void
via_debug_get_state(int which, via_debug_state_t *out)
{
	if (which < 0 || which > 1) {
		return;
	}
	const via_t *v = &via[which];
	for (int i = 0; i < 15; i++) {
		out->regs[i] = v->registers[i];
	}
	out->timer_count[0]   = (uint16_t)v->timer_count[0];
	out->timer_count[1]   = (uint16_t)v->timer_count[1];
	out->timer_latch[0]   = ((uint16_t)v->registers[7] << 8) | v->registers[6];
	out->timer_latch[1]   = v->registers[8]; // T2 only has latch low byte
	out->timer_running[0] = v->timer_running[0];
	out->timer_running[1] = v->timer_running[1];
	out->timer1_m1        = v->timer1_m1;
	out->pb7_output       = v->pb7_output;
}

// ─── Save states ─────────────────────────────────────────────────────────────
//
// Both units, saved whether or not VIA2 is fitted: the layout stays the same
// and an unfitted unit's state is simply never used.

static void
via_unit_io(via_t *v, ss_writer *w, ss_reader *r, int version)
{
	for (int i = 0; i < 2; i++) {
		if (w) ss_put_u32(w, v->timer_count[i]); else v->timer_count[i] = ss_get_u32(r);
	}
	// Before version 5, a PB6 pulse count that was always 0.
	if (r && version < 5) (void)ss_get_u32(r);
	if (w) ss_put(w, v->registers, sizeof v->registers); else ss_get(r, v->registers, sizeof v->registers);
	if (w) ss_put_bool(w, v->timer1_m1); else v->timer1_m1 = ss_get_bool(r);
	for (int i = 0; i < 2; i++) {
		if (w) ss_put_bool(w, v->timer_running[i]); else v->timer_running[i] = ss_get_bool(r);
	}
	if (w) ss_put_bool(w, v->pb7_output); else v->pb7_output = ss_get_bool(r);
	// Version 1 has no loaded flags: a state is saved between instructions,
	// where a CPU write's cycle has always ended. A debugger write may not.
	for (int i = 0; i < 2; i++) {
		if (w) ss_put_bool(w, v->timer_loaded[i]); else v->timer_loaded[i] = version >= 2 && ss_get_bool(r);
	}
	// Version 3 adds the pins. Before it, the ports read as their output
	// registers and nothing moved a control pin.
	if (w || version >= 3) {
		uint8_t *bytes[] = { &v->pa_pins, &v->pb_pins, &v->ira, &v->irb, &v->ca2_pulse, &v->cb2_pulse };
		bool    *flags[] = { &v->ca1, &v->ca2, &v->cb1, &v->cb2, &v->ca2_hs, &v->cb2_hs };
		for (size_t i = 0; i < sizeof bytes / sizeof bytes[0]; i++) {
			if (w) ss_put_u8(w, *bytes[i]); else *bytes[i] = ss_get_u8(r);
		}
		for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++) {
			if (w) ss_put_bool(w, *flags[i]); else *flags[i] = ss_get_bool(r);
		}
	} else {
		v->pa_pins = v->registers[1];
		v->pb_pins = v->registers[0];
		v->ira = v->irb = 0;
		v->ca2_pulse = v->cb2_pulse = 0;
		v->ca1 = v->ca2 = v->cb1 = v->cb2 = true;
		v->ca2_hs = v->cb2_hs = false;
	}
	// Version 4 adds the shift register. Before it, the SR never shifted.
	if (w || version >= 4) {
		bool *flags[] = { &v->sr_counting, &v->sr_cb1, &v->sr_cb2, &v->sr_shift, &v->sr_out };
		if (w) ss_put_u8(w, v->sr_count); else v->sr_count = ss_get_u8(r);
		for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++) {
			if (w) ss_put_bool(w, *flags[i]); else *flags[i] = ss_get_bool(r);
		}
	} else {
		v->sr_count = 0;
		v->sr_counting = false;
		v->sr_cb1 = true;
		v->sr_cb2 = v->registers[10] >> 7;
		v->sr_shift = v->sr_out = false;
	}
	// Version 5 adds PB6 for T2's pulse counting. Before it, nothing reached PB6.
	if (w || version >= 5) {
		bool *flags[] = { &v->pb6, &v->pb6_fell, &v->t2_zero };
		for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++) {
			if (w) ss_put_bool(w, *flags[i]); else *flags[i] = ss_get_bool(r);
		}
	} else {
		v->pb6 = true;
		v->pb6_fell = v->t2_zero = false;
	}
	// Version 6 adds the flag the next step's interrupt poll may need.
	if (w || version >= 6) {
		if (w) ss_put_bool(w, v->irq_pen); else v->irq_pen = ss_get_bool(r);
	} else {
		v->irq_pen = (v->registers[13] & v->registers[14]) != 0;
	}
	if (r) v->consumed = 0;
}

void
via_state_save(ss_writer *w)
{
	ss_begin(w, "VIA ", 6);
	via_unit_io(&via[0], w, NULL, 6);
	via_unit_io(&via[1], w, NULL, 6);
	ss_end(w);
}

void
via_state_load(ss_reader *r)
{
	const int version = ss_open(r, "VIA ");
	via_unit_io(&via[0], NULL, r, version);
	via_unit_io(&via[1], NULL, r, version);
	if (version < 5) via[0].pb6 = serial_port_read_clk();
	ss_close(r);
}
