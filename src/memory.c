// Commander X16 Emulator
// Copyright (c) 2019 Michael Steil
// All rights reserved. License: 2-clause BSD

#include <sys/types.h>
#include <string.h>
#include <stdlib.h>
#include "compat.h"
#include <time.h>
#include <inttypes.h>
#include "glue.h"
#include "dbg_load.h"
#include "via.h"
#include "memory.h"
#include "video.h"
#include "ymglue.h"
#include "cpu/fake6502.h"
#include "wav_recorder.h"
#include "audio.h"
#include "cartridge.h"
#include "iso_8859_15.h"
#include "midi.h"
#include "debug_core.h"
#include "debugger.h"
#include "io_trace.h"
#include "perf_budget.h"
#include "x16_hash.h"
#include "savestate.h"
#include "audio_events.h"

uint8_t ram_bank;
uint8_t rom_bank;

uint8_t *RAM, *BRAM;
uint8_t ROM[ROM_SIZE];
extern uint8_t *CART;
extern bool headless;

static uint8_t addr_ym = 0;

// Defined below, next to the I/O dispatch it belongs to; declared here because
// memory_init() installs it.
static void io_trace_cpu_context(uint16_t *pc, uint8_t *pc_bank, uint32_t *cycles);
static void ym_lost_write(uint8_t reg, uint8_t val);

bool randomizeRAM = false;
// -seed: fill from a private PRNG instead of rand() seeded from the clock.
static bool     randomSeeded = false;
static uint32_t randomSeed   = 0;
bool reportUninitializedAccess = false;
const char *reportUsageStatisticsFilename = NULL;
bool *RAM_access_flags, *BRAM_access_flags;
uint64_t *RAM_system_reads;
uint64_t *RAM_system_writes;
uint64_t *RAM_banked_reads[256];
uint64_t *RAM_banked_writes[256];
uint64_t *ROM_banked_reads[256];
uint64_t *ROM_banked_writes[256];	// shouldn't occur for obvious reasons unless Bonk RAM is installed in a cart


static uint32_t clock_snap = 0UL;
static uint32_t clock_base = 0UL;

#define DEVICE_EMULATOR (0x9fb0)

void cpuio_write(uint8_t reg, uint8_t value);

void
memory_init()
{
	// The trace stamps each event with the PC and cycle count, which io_trace.c
	// cannot reach for itself without pulling the CPU into every target that
	// links memory.c -- including the two unit tests that pair it with fake
	// devices. Handing it a provider keeps that module dependency-free.
	io_trace_set_context_provider(io_trace_cpu_context);
	YM_set_lost_write_handler(ym_lost_write);

	// Initialize RAM array
	RAM = calloc(RAM_SIZE, sizeof(uint8_t));
	BRAM = calloc(BRAM_SIZE, sizeof(uint8_t));

	if(reportUsageStatisticsFilename!=NULL) {
		RAM_system_reads = calloc(num_banks * BANK_SIZE, sizeof(uint64_t));
		RAM_system_writes = calloc(num_banks * BANK_SIZE, sizeof(uint64_t));
		for(int bank=0; bank<256; ++bank) {
			RAM_banked_reads[bank] = calloc(8192, sizeof(uint64_t));
			RAM_banked_writes[bank] = calloc(8192, sizeof(uint64_t));
			ROM_banked_reads[bank] = calloc(16384, sizeof(uint64_t));
			ROM_banked_writes[bank] = calloc(16384, sizeof(uint64_t));
		}
	}


	// Randomize all RAM (if option selected)
	if (randomizeRAM && randomSeeded) {
		// A fixed seed: the same bytes every run, whatever else calls rand().
		x16_fill_random(RAM, RAM_SIZE, randomSeed, 1);
		memset(&RAM[0x9f00], 0, 0x10000 - 0x9f00);   // the unused hole stays 0, as below
		x16_fill_random(BRAM, BRAM_SIZE, randomSeed, 2);
	} else if (randomizeRAM) {
		time_t t;
		srand((unsigned)time(&t));
		for (int i = 0; i < RAM_SIZE; i++) {
			if (i >= 0x9f00 && i < 0x10000) {
				// Leave the unused hole in the address space at 0
				// Memory dumps will likely confuse people less often
				RAM[i] = 0;
			} else {
				RAM[i] = rand();
			}
		}
		for (int i = 0; i < BRAM_SIZE; i++) {
			BRAM[i] = rand();
		}
	}

	// Initialize RAM access flag array (if option selected)
	if (reportUninitializedAccess) {
		RAM_access_flags = (bool*) malloc(RAM_SIZE * sizeof(bool));
		for (int i = 0; i < RAM_SIZE; i++) {
			RAM_access_flags[i] = false;
		}
		BRAM_access_flags = (bool*) malloc(BRAM_SIZE * sizeof(bool));
		for (int i = 0; i < BRAM_SIZE; i++) {
			BRAM_access_flags[i] = false;
		}
	}

	memory_reset();
}

void
memory_reset()
{
	// default banks are 0
	memory_set_ram_bank(0);
	memory_set_rom_bank(0);
	RAM[0] = 0;
	RAM[1] = 0;
}

void
memory_report_uninitialized_access(bool value)
{
	reportUninitializedAccess = value;
}

void
memory_report_usage_statistics(const char *filename) {
	reportUsageStatisticsFilename = filename;
}

void
memory_randomize_ram(bool value)
{
	randomizeRAM = value;
}

void
memory_set_random_seed(uint32_t seed)
{
	randomSeed   = seed;
	randomSeeded = true;
}

void
memory_initialize_cart(uint8_t *mem)
{
	if(randomizeRAM && randomSeeded) {
		x16_fill_random(mem, 0x4000, randomSeed, 3);
	} else if(randomizeRAM) {
		for(int i=0; i<0x4000; ++i) {
			mem[i] = rand();
		}
	} else {
		memset(mem, 0, 0x4000);
	}
}

//
// interface for fake6502
//
// if debugOn then reads memory only for debugger; no I/O, no side effects whatsoever

static const char *format_addr(uint16_t address, uint8_t bank, uint8_t x16Bank) {
	static char buffer[2 + 1 + 4 + 1];

	if (bank == 0 && address >= 0xA000) {
		if (address >= 0xA000) {
			snprintf(buffer, sizeof(buffer), "%02X:%04X", x16Bank, address);
		}
	}
	else if (is_gen2) {
		snprintf(buffer, sizeof(buffer), "%02X %04X", bank, address);
	} else {
		snprintf(buffer, sizeof(buffer), "%04X", address);
	}

	return buffer;
}

// The X16 RAM/ROM bank that the code at `address` (bank 0) is running from.
static uint8_t x16_bank_of(uint16_t address) {
	if (address < 0xa000) {
		return 0;
	} else if (address < 0xc000) {
		return memory_get_ram_bank();
	} else {
		return memory_get_rom_bank();
	}
}

// The chip noticed it as the slot scan ran, a few instructions after the
// writes; the usual cause is a sound driver that does not wait for bit 7 of
// $9F41 to clear.
static void ym_lost_write(uint8_t reg, uint8_t val) {
	printf("YM2151 lost a write: reg $%02X = $%02X was replaced before the chip took it, near PC %s\n",
	       reg, val, format_addr(opcode_addr, regs.k, x16_bank_of(opcode_addr)));
}

// The last value on the data bus. An address nothing drives reads as this:
// the bus holds its charge between cycles.
static uint8_t bus_value;

// The 65C816 puts the bank address on the data bus in the first half of every
// cycle, so that is what an undriven address reads (hwtest HW0B, HW1, HW2 on a
// W65C816S; measured for bank 0).
static inline void
bus_cycle_start(uint8_t bank)
{
	if (regs.is65c816) {
		bus_value = bank;
	}
}

// Undriven banked RAM or ROM.
static inline uint8_t
open_bank_read(uint16_t address, bool debugOn)
{
	if (regs.is65c816) {
		return debugOn ? 0 : bus_value;
	}
	return (address >> 8) & 0xff;
}

uint8_t
memory_bus_value(void)
{
	return bus_value;
}

static inline uint8_t
guest_read(uint16_t address, uint8_t bank) {
	// Report access to uninitialized RAM (if option selected)
	if (reportUninitializedAccess) {
		if (bank == 0) {
			uint8_t pc_x16_bank = x16_bank_of(opcode_addr);

			if (address >= 0xa000 && address < 0xc000) {
				if (memory_get_ram_bank() < num_ram_banks && BRAM_access_flags[(memory_get_ram_bank() << 13) + address - 0xa000] == false){
					printf("Warning: %02X:%04X accessed uninitialized RAM address %02X:%04X\n", pc_x16_bank, opcode_addr, memory_get_ram_bank(), address);
				}
			}
		}

		if (bank != 0 || address < 0x9f00) {
			if (RAM_access_flags[bank * BANK_SIZE + address] == false) {
				printf("Warning: %s accessed uninitialized RAM address %02X %04X\n", format_addr(opcode_addr, regs.k, 0), bank, address);
			}
		}
	}

    if (reportUsageStatisticsFilename!=NULL) {
      if (bank != 0 || address < 0xa000) {
        RAM_system_reads[bank * BANK_SIZE + address]++;
      } else if (address < 0xc000) {
        RAM_banked_reads[memory_get_ram_bank()][address-0xa000]++;
      } else {
		ROM_banked_reads[rom_bank][address-0xc000]++;
      }
    }

	return real_read6502(address, bank, false, USE_CURRENT_X16_BANK);
}

// The check comes after the read, so a watched I/O register has its side effect
// and the watch sees the value the program received. Debugger reads go through
// debug_read6502() and never arrive here.
uint8_t
read6502(uint16_t address, uint8_t bank) {
	bus_cycle_start(bank);
	if (!is_gen2) bank = 0;
	const uint8_t value = guest_read(address, bank);
	bus_value = value;
	cpu_bus_index++;
	if (debug_wp_armed_cpu_read > 0 && bank == 0 && debug_wp_check_read(address, value, false)) {
		DEBUGBreakOnWatchpoint();
	}
	return value;
}

uint8_t
fetch6502(uint16_t address, uint8_t bank) {
	bus_cycle_start(bank);
	if (!is_gen2) bank = 0;
	const uint8_t value = guest_read(address, bank);
	bus_value = value;
	cpu_bus_index++;
	if (debug_wp_armed_cpu_read > 0 && bank == 0 && debug_wp_check_read(address, value, true)) {
		DEBUGBreakOnWatchpoint();
	}
	return value;
}

// A bus cycle whose data the CPU discards. Only the I/O page sees it as an
// access; elsewhere it still leaves its value on the bus. The I/O decode uses
// the address alone; the 65C816's VDA and VPA do not take part, so its
// internal cycles reach a device like any other.
void
dummy6502(uint16_t address, uint8_t bank, bool write, uint8_t value)
{
	bus_cycle_start(bank);
	if (!is_gen2) bank = 0;
	if (write) {
		if (bank == 0 && address >= 0x9f00 && address < 0xa000) {
			real_write6502(address, 0, value, false);
		}
		bus_value = value;
	} else if (bank == 0 && address >= 0x9f00 && address < 0xa000) {
		bus_value = real_read6502(address, 0, false, USE_CURRENT_X16_BANK);
	} else {
		bus_value = real_read6502(address, bank, true, USE_CURRENT_X16_BANK);
	}
	cpu_bus_index++;
}

// Which device an I/O-page address belongs to, for the trace. Kept here rather
// than in io_trace.c because the MIDI card's base address is configurable, so
// only the dispatch below actually knows the map.
//
// $9F3E/$9F3F are reported as IO_DEV_SPI, not IO_DEV_VERA: they are VERA
// registers, but they are also the sole path to the SD card, and VERA capture
// is off by default because its data ports would swamp the ring.
static io_device_t
io_trace_device_for(uint16_t address)
{
	if (address >= 0x9f00 && address < 0x9f10) {
		return IO_DEV_VIA1;
	} else if (has_via2 && address >= 0x9f10 && address < 0x9f20) {
		return IO_DEV_VIA2;
	} else if (address >= 0x9f3e && address < 0x9f40) {
		return IO_DEV_SPI;
	} else if (address >= 0x9f20 && address < 0x9f40) {
		return IO_DEV_VERA;
	} else if (address >= 0x9f40 && address < 0x9f60) {
		return (address & 0x01) != 0 ? IO_DEV_YM : IO_DEV_OPENBUS;
	} else if (address >= 0x9fb0 && address < 0x9fc0) {
		return IO_DEV_EMU;
	} else if (has_midi_card && (address & 0xfff0) == midi_card_addr) {
		return IO_DEV_MIDI;
	}
	return IO_DEV_OPENBUS;
}

// Stamps trace events with where the machine was when they happened. Installed
// from memory_init() so io_trace.c itself need not know about the CPU.
static void
io_trace_cpu_context(uint16_t *pc, uint8_t *pc_bank, uint32_t *cycles)
{
	*pc      = regs.pc;
	*pc_bank = regs.k;
	*cycles  = clockticks6502;
}

// The I/O page dispatch, lifted out of real_read6502() so the value it produces
// can be traced. Reads here have side effects -- VERA's data ports
// auto-increment, the SPI port consumes a byte -- so the caller records what
// this returned and never re-reads to find out.
// Cycles since the devices were last stepped, up to the access in progress.
// The VIAs, VERA and the sound chips count every cycle, so a program's access
// first brings them up to its own cycle of the instruction; the main loop steps
// the rest. A slow access's own wait cycles come first.
static inline unsigned
cpu_access_offset(void)
{
	return (unsigned)(clockticks6502 + cpu_bus_index - cpu_step_base);
}

// VERA acts on a data-port read once the strobe has ended and passed its
// three-stage synchroniser (top.v:258-266); only then does the address step
// and the fetch-ahead start (addr_data.v:549-552, 893-896). A read of the same
// port on the very next CPU cycle comes before that fetch lands and returns the
// byte the previous read returned, though the address still steps. Two such
// reads happen only inside one instruction (a read-modify-write, an indexing
// cycle), so this needs no saving.
static uint32_t data_port_cycle[2];
static uint8_t  data_port_value[2];
static bool     data_port_valid[2];

static uint8_t
vera_data_port_read(uint16_t address)
{
	const int port = (address & 0x1f) - 3;
	const uint32_t now = clockticks6502 + cpu_bus_index;
	uint8_t value = video_read(address & 0x1f, false);
	if (data_port_valid[port] && now - data_port_cycle[port] == 1) {
		value = data_port_value[port];
	}
	data_port_cycle[port] = now;
	data_port_value[port] = value;
	data_port_valid[port] = true;
	return value;
}

static uint8_t
io_read(uint16_t address, bool debugOn)
{
	// Only IO2 ($9F40-$9F5F, the YM2151) inserts wait states. IO3-IO7
	// ($9F60-$9FFF) run at full speed, as the rest of the I/O page does.
	if (address >= 0x9f00 && address < 0x9f10) {
		if (!debugOn) via1_catch_up(cpu_access_offset());
		return via1_read(address & 0xf, debugOn);
	} else if (has_via2 && (address >= 0x9f10 && address < 0x9f20)) {
		if (!debugOn) via2_catch_up(cpu_access_offset());
		return via2_read(address & 0xf, debugOn);
	} else if (address >= 0x9f20 && address < 0x9f40) {
		if (!debugOn && !headless) {
			video_catch_up(cpu_access_offset());
			audio_catch_up(cpu_access_offset());
		}
		if (!debugOn && ((address & 0x1f) == 3 || (address & 0x1f) == 4)) {
			return vera_data_port_read(address);
		}
		return video_read(address & 0x1f, debugOn);
	} else if (address >= 0x9f40 && address < 0x9f60) {
		// slow IO2 range
		if (!debugOn) {
			clockticks6502 += 3;
		}
		if ((address & 0x01) != 0) { // partial decoding in this range
			// A debug read must not flush audio: audio_render() advances
			// the render write position, and the "no side effects"
			// guarantee is what lets the debugger sweep the I/O page.
			if (!debugOn) {
				if (!headless) audio_catch_up(cpu_access_offset());
				audio_render();
			}
			return YM_read_status();
		}
		// The even addresses read $FF, not the bus (hwtest HW6 record $61).
		return 0xff;
	} else if (address >= 0x9fb0 && address < 0x9fc0) {
		// emulator state
		return emu_read(address & 0xf, debugOn);
	} else if (has_midi_card && (address & 0xfff0) == midi_card_addr) {
		// midi card
		return midi_serial_read(address & 0xf, debugOn);
	} else {
		// future expansion
		return debugOn && regs.is65c816 ? 0 : bus_value;
	}
}

uint8_t
real_read6502(uint16_t address, uint8_t bank, bool debugOn, int16_t x16Bank)
{
	if (is_gen2 && bank != 0) { // RAM
		if (bank < num_banks) {
			return RAM[bank * BANK_SIZE + address];
		} else {
			return (address >> 8) & 0xff; // open bus read
		}
	}

	if (address < 0x9f00) { // RAM
		return RAM[address];
	} else if (address < 0xa000) { // I/O
		const uint8_t value = io_read(address, debugOn);
		// A debug read stays out of the trace entirely. The trace records what
		// the machine did; the debugger sweeping the I/O page to draw itself is
		// not the machine, and letting it in would mean the act of watching
		// filled the ring with its own observations.
		if (!debugOn) {
			const io_device_t dev = io_trace_device_for(address);
			if (io_trace_wants(dev)) {
				io_trace_access(dev, address, value, false);
			}
		}
		return value;
	} else if (address < 0xc000) { // banked RAM
		int ramBank = x16Bank >= 0 ? (uint8_t)x16Bank : memory_get_ram_bank();
		if (ramBank < num_ram_banks) {
			return BRAM[(ramBank << 13) + address - 0xa000];
		} else {
			return open_bank_read(address, debugOn);
		}
	} else { // banked ROM
		int romBank = x16Bank >= 0 ? (uint8_t)x16Bank : rom_bank;
		if (romBank < 32) {
			return ROM[(romBank << 14) + address - 0xc000];
		} else {
			if (!CART) {
				return open_bank_read(address, debugOn);
			}
			return cartridge_read(address, romBank);
		}
	}
}

void
write6502(uint16_t address, uint8_t bank, uint8_t value)
{
	real_write6502(address, bank, value, false);
	bus_value = value;
	cpu_bus_index++;
}

void
real_write6502(uint16_t address, uint8_t bank, uint8_t value, bool debugOn)
{
	if (!is_gen2) bank = 0;

	if(reportUsageStatisticsFilename!=NULL) {
		if (bank != 0 || address < 0xa000) {
			RAM_system_writes[bank * BANK_SIZE + address]++;
		} else if (address < 0xc000) {
			RAM_banked_writes[memory_get_ram_bank()][address-0xa000]++;
		} else {
			// this is weird, but it does occur. And cartridges can install "Bonk RAM" in place of ROM.
			ROM_banked_writes[rom_bank][address-0xc000]++;
		}
	}

	// Update RAM access flag
	if (reportUninitializedAccess) {
		if (bank != 0 || address < 0xa000) {
			RAM_access_flags[bank * BANK_SIZE + address] = true;
		} else if (address < 0xc000) {
			if (memory_get_ram_bank() < num_ram_banks)
				BRAM_access_flags[(memory_get_ram_bank() << 13) + address - 0xa000] = true;
		}
	}

	// Memory write watchpoints. The scan is skipped entirely while none are
	// set, so this costs one comparison per store outside a debugging session.
	// Only bank 0 is watched: a non-zero program bank on Gen2 is flat RAM in a
	// separate address space, which a 16-bit watch address cannot name.
	//
	// A debug write is not a store the program made, so it reports nothing: a
	// watchpoint answers "when does the program touch this?", and breaking on
	// the debugger's own edit answers a question nobody asked.
	if (!debugOn && debug_wp_armed_cpu_write > 0 && bank == 0 && debug_wp_check_write(address, value)) {
		DEBUGBreakOnWatchpoint();
	}

	// A store is the signal the budget's spin detector runs on: a loop that
	// writes nothing is waiting, and a loop that writes is computing. A debug
	// write is excluded for the same reason it is excluded from watchpoints and
	// the I/O trace -- the debugger poking memory is not the program running.
	if (!debugOn) {
		perf_budget_note_store();
	}

	// Write to memory
	if (is_gen2 && bank != 0) {
		if (bank < num_banks) {
			RAM[bank * BANK_SIZE + address] = value;
		}
		return;
	}

	// Write to CPU I/O ports
	if (address < 2) {
		cpuio_write(address, value);
	}
	// Write to memory
	if (address < 0x9f00) { // RAM
		RAM[address] = value;
	} else if (address < 0xa000) { // I/O
		// Traced before dispatch, so that a decoded event the device emits in
		// response -- an SD command completing, a file being opened -- is
		// ordered after the write that caused it.
		//
		// A debug write stays out of the trace for the same reason a debug read
		// does: the trace records what the machine did, and the debugger poking
		// a register on the user's behalf is not the machine.
		if (!debugOn) {
			const io_device_t dev = io_trace_device_for(address);
			if (io_trace_wants(dev)) {
				io_trace_access(dev, address, value, true);
			}
			if (io_write_tap) {
				io_write_tap(address, value);
			}
		}
		if (address >= 0x9f00 && address < 0x9f10) {
			if (!debugOn) via1_catch_up(cpu_access_offset());
			via1_write(address & 0xf, value);
		} else if (has_via2 && (address >= 0x9f10 && address < 0x9f20)) {
			if (!debugOn) via2_catch_up(cpu_access_offset());
			via2_write(address & 0xf, value);
		} else if (address >= 0x9f20 && address < 0x9f40) {
			// video_write() has no debugOn parameter -- eighty-odd call sites
			// would have to change to give it one -- so the debugger announces
			// itself instead. VERA's bandwidth accounting must not charge the
			// guest for a poke the developer made from a memory view.
			if (!debugOn && !headless) {
				video_catch_up(cpu_access_offset());
				audio_catch_up(cpu_access_offset());
			}
			video_set_debug_write(debugOn);
			video_write(address & 0x1f, value);
			video_set_debug_write(false);
		} else if (address >= 0x9f40 && address < 0x9f60) {
			// slow IO2 range
			if (!debugOn) {
				clockticks6502 += 3;
			}
			// Both ports are partially decoded. audio_render() brings the
			// chip up to now, so the write lands at its own cycle: one
			// before the access ends (hwtest HW12 record $D9, the end of
			// busy; HW11 record $D4, its start).
			const uint8_t port = address & 0x01;
			if (!debugOn && !headless) audio_catch_up(cpu_access_offset() - 1);
			audio_render();
			if (port == 0) {
				addr_ym = value;
			}
			if (YM_write(port, value)) {
				// Both ports share one latch, which the chip reads two cycles
				// (about 9 CPU clocks) after a write.
				printf("YM2151 writes too close together: $%02X to the %s port at PC %s overwrites the previous byte\n",
				       value, port ? "data" : "address",
				       debugOn ? "(debugger write)" : format_addr(opcode_addr, regs.k, x16_bank_of(opcode_addr)));
			}
			if (port == 1 && audio_events_on && !debugOn) {
				audio_events_ym_write(addr_ym, value); // x16/step "audio"
			}
		} else if (address >= 0x9fb0 && address < 0x9fc0) {
			// emulator state
			emu_write(address & 0xf, value);
		} else if (has_midi_card && (address & 0xfff0) == midi_card_addr) {
			midi_serial_write(address & 0xf, value);
		} else {
			// future expansion
		}
	} else if (address < 0xc000) { // banked RAM
		if (memory_get_ram_bank() < num_ram_banks) {
			BRAM[(memory_get_ram_bank() << 13) + address - 0xa000] = value;
		}
	} else { // ROM
		if (rom_bank >= 32) { // Cartridge ROM/RAM
			cartridge_write(address, rom_bank, value);
		}
		// ignore if base ROM (banks 0-31)
	}
}

void
vp6502()
{
	memory_set_rom_bank(0);
}

//
// saves the memory content into a file
//

void
memory_save(SDL_RWops *f, bool dump_ram, bool dump_bank)
{
	if (dump_ram) {
		SDL_RWwrite(f, &RAM[0], sizeof(uint8_t), is_gen2 ? num_banks * BANK_SIZE : 0xa000);
	}
	if (dump_bank) {
		SDL_RWwrite(f, &BRAM[0], sizeof(uint8_t), (num_ram_banks * 8192));
	}
}


void writestring(SDL_RWops *f, const char *string) {
	SDL_RWwrite(f, string, strlen(string), 1);
}

void memory_dump_usage_counts() {
	if(reportUsageStatisticsFilename==NULL)
		return;

	SDL_RWops *f = SDL_RWFromFile(reportUsageStatisticsFilename, "w");
	if (!f) {
		printf("Cannot write to %s!\n", reportUsageStatisticsFilename);
		return;
	}

	writestring(f, "Usage counts of all memory locations. Locations not printed have count zero.\n");
	writestring(f, "Tip: use 'sort -r -n -k 3' to sort it so it shows the most used at the top.\n");
	writestring(f, "\nsystem RAM reads:\n");
	int addr;
	char buf[100];
	for(addr=0; addr<num_banks * BANK_SIZE; ++addr) {
		if(RAM_system_reads[addr]>0) {
			SDL_RWwrite(f, buf, snprintf(buf, sizeof(buf), "r %04x %" PRIu64 "\n", addr, RAM_system_reads[addr]), 1);
		}
	}
	writestring(f, "\nsystem RAM writes:\n");
	for(addr=0; addr<65536; ++addr) {
		if(RAM_system_writes[addr]>0) {
			SDL_RWwrite(f, buf, snprintf(buf, sizeof(buf), "w %04x %" PRIu64 "\n", addr, RAM_system_writes[addr]), 1);
		}
	}
	writestring(f, "\nbanked RAM reads:\n");
	int bank;
	for(bank=0; bank<256; ++bank) {
		for(addr=0; addr<8192; ++addr) {
			if(RAM_banked_reads[bank][addr]>0) {
				SDL_RWwrite(f, buf, snprintf(buf, sizeof(buf), "r %02x:%04x %" PRIu64 "\n", bank, addr+0xa000, RAM_banked_reads[bank][addr]), 1);
			}
		}
	}
	writestring(f, "\nbanked RAM writes:\n");
	for(bank=0; bank<256; ++bank) {
		for(addr=0; addr<8192; ++addr) {
			if(RAM_banked_writes[bank][addr]>0) {
				SDL_RWwrite(f, buf, snprintf(buf, sizeof(buf), "w %02x:%04x %" PRIu64 "\n", bank, addr+0xa000, RAM_banked_writes[bank][addr]), 1);
			}
		}
	}
	writestring(f, "\nbanked ROM reads:\n");
	for(bank=0; bank<256; ++bank) {
		for(addr=0; addr<16384; ++addr) {
			if(ROM_banked_reads[bank][addr]>0) {
				SDL_RWwrite(f, buf, snprintf(buf, sizeof(buf), "r %02x:%04x %" PRIu64 "\n", bank, addr+0xc000, ROM_banked_reads[bank][addr]), 1);
			}
		}
	}
	writestring(f, "\nbanked ROM / 'Bonk RAM' writes:\n");
	for(bank=0; bank<256; ++bank) {
		for(addr=0; addr<16384; ++addr) {
			if(ROM_banked_writes[bank][addr]>0) {
				SDL_RWwrite(f, buf, snprintf(buf, sizeof(buf), "w %02x:%04x %" PRIu64 "\n", bank, addr+0xc000, ROM_banked_writes[bank][addr]), 1);
			}
		}
	}

	SDL_RWclose(f);
}


///
///
///

void
memory_set_ram_bank(uint8_t bank)
{
	ram_bank = bank;
}

uint8_t
memory_get_ram_bank()
{
	return ram_bank;
}

void
memory_set_rom_bank(uint8_t bank)
{
	rom_bank = bank;
}

uint8_t
memory_get_rom_bank()
{
	return rom_bank;
}

void
cpuio_write(uint8_t reg, uint8_t value)
{
	switch (reg) {
		case 0:
			memory_set_ram_bank(value);
			break;
		case 1:
			memory_set_rom_bank(value);
			break;
	}
}

// Control the GIF recorder
void
emu_recorder_set(gif_recorder_command_t command)
{
	// turning off while recording is enabled
	if (command == RECORD_GIF_PAUSE && record_gif != RECORD_GIF_DISABLED) {
		record_gif = RECORD_GIF_PAUSED; // need to save
	}
	// turning on continuous recording
	if (command == RECORD_GIF_RESUME && record_gif != RECORD_GIF_DISABLED) {
		record_gif = RECORD_GIF_ACTIVE;		// activate recording
	}
	// capture one frame
	if (command == RECORD_GIF_SNAP && record_gif != RECORD_GIF_DISABLED) {
		record_gif = RECORD_GIF_SINGLE;		// single-shot
	}
}

//
// read/write emulator state (feature flags)
//
// 0: debugger_enabled
// 1: log_video
// 2: log_keyboard
// 3: echo_mode
// 4: save_on_exit
// 5: record_gif
// 6: record_wav
// 7: cmd key toggle
// 8: write: reset cpu clock counter
// 8: read: snapshots cpu clock counter and reads the LSB bits 0-7
// 9: write: output debug byte 1
// 9: read: cpu clock bits 8-15
// 10: write: output debug byte 2
// 10: read: cpu clock bits 16-23
// 11: write: write character to STDOUT of console
// 11: read: cpu clock MSB bits 24-31
// 12: write: performance budget marker (see perf_budget.h for the protocol)
// 12: read: marker protocol version, so guest code can feature-detect
// POKE $9FB3,1:PRINT"ECHO MODE IS ON":POKE $9FB3,0
void
emu_write(uint8_t reg, uint8_t value)
{
	bool v = value != 0;
	switch (reg) {
		// Also told to dbg_load: it follows the debugger by default, and the
		// machine can switch the debugger on here long after startup. The
		// graphical debugger counts as "a debugger is on" too, so a guest
		// clearing this register must not switch .dbg loading off underneath
		// a running -imgui session.
		case 0: debugger_enabled = v; dbg_load_note_debugger(v || imgui_debugger_enabled); break;
		case 1: log_video = v; break;
		case 2: log_keyboard = v; break;
		case 3: echo_mode = value; break;
		case 4: save_on_exit = v; break;
		case 5: emu_recorder_set((gif_recorder_command_t) value); break;
		case 6: wav_recorder_set((wav_recorder_command_t) value); break;
		case 7: disable_emu_cmd_keys = v; break;
		case 8: clock_base = clockticks6502; break;
		case 9: printf("User debug 1: $%02x\n", value); fflush(stdout); break;
		case 10: printf("User debug 2: $%02x\n", value); fflush(stdout); break;
		case 11: {
			if (value == 0x09 || value == 0x0a || value == 0x0d || (value >= 0x20 && value < 0x7f)) {
				printf("%c", value);
			} else if (value >= 0xa1) {
				print_iso8859_15_char((char) value);
			} else {
				printf("\xef\xbf\xbd"); // �
			}
			fflush(stdout);
			break;
		}
		case 12: perf_budget_marker_write(value); break;
		default: printf("WARN: Invalid register %x\n", DEVICE_EMULATOR + reg);
	}
}

uint8_t
emu_read(uint8_t reg, bool debugOn)
{
	if (reg == 0) {
		return debugger_enabled ? 1 : 0;
	} else if (reg == 1) {
		return log_video ? 1 : 0;
	} else if (reg == 2) {
		return log_keyboard ? 1 : 0;
	} else if (reg == 3) {
		return echo_mode;
	} else if (reg == 4) {
		return save_on_exit ? 1 : 0;
	} else if (reg == 5) {
		return record_gif;
	} else if (reg == 6) {
		return wav_recorder_get_state();
	} else if (reg == 7) {
		return disable_emu_cmd_keys ? 1 : 0;

	} else if (reg == 8) {
		if (!debugOn)
			clock_snap = clockticks6502 - clock_base;
		return (clock_snap >> 0) & 0xff;
	} else if (reg == 9) {
		return (clock_snap >> 8) & 0xff;
	} else if (reg == 10) {
		return (clock_snap >> 16) & 0xff;
	} else if (reg == 11) {
		return (clock_snap >> 24) & 0xff;

	} else if (reg == 12) {
		return perf_budget_marker_read();
	} else if (reg == 13) {
		return keymap;
	} else if (reg == 14) {
		return '1'; // emulator detection
	} else if (reg == 15) {
		return '6'; // emulator detection
	}
	if (!debugOn) printf("WARN: Invalid register %x\n", DEVICE_EMULATOR + reg);
	return -1;
}

// ─── Save states ─────────────────────────────────────────────────────────────
//
// RAM (low RAM plus, on the 65C816 machine, its extra banks), every banked-RAM
// bank, both bank selects, the latched YM2151 register address, the
// emulator's cycle-counter registers at $9FB8 and (from chunk version 2) the
// last value on the data bus. ROM is not saved: it is part of
// the machine's configuration, which a state is checked against.

void
memory_state_save(ss_writer *w)
{
	ss_begin(w, "MEM ", 2);
	ss_put_u8(w, ram_bank);
	ss_put_u8(w, rom_bank);
	ss_put_u8(w, addr_ym);
	ss_put_u32(w, clock_base);
	ss_put_u32(w, clock_snap);
	ss_put(w, RAM, RAM_SIZE);
	ss_put(w, BRAM, BRAM_SIZE);
	ss_put_u8(w, bus_value);
	ss_end(w);
}

void
memory_state_load(ss_reader *r)
{
	const int version = ss_open(r, "MEM ");
	ram_bank   = ss_get_u8(r);
	rom_bank   = ss_get_u8(r);
	addr_ym    = ss_get_u8(r);
	clock_base = ss_get_u32(r);
	clock_snap = ss_get_u32(r);
	ss_get(r, RAM, RAM_SIZE);
	ss_get(r, BRAM, BRAM_SIZE);
	bus_value  = version >= 2 ? ss_get_u8(r) : 0x9f;
	ss_close(r);
}
