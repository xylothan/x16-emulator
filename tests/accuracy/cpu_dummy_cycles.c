// CPU dummy bus cycles as seen by a device on the I/O page.
//
// ORACLE: SingleStepTests/65x02 wdc65c02/v1 and SingleStepTests/65816 v1, the
// per-cycle bus traces in tests/pt/, for each opcode named below.
// ORACLE: hwtest HW1 record $41 on a W65C02S X16 (VERA 49.2.0): VERA ADDR0
// steps per instruction on DATA0, overriding the 65C02 traces for the
// indexing cycle without a carry.
// ORACLE: hwtest HW1 record $41 and HW10 record $C1 on a W65C816S X16: ADDR0
// steps and bytes written, for TSB, TRB, MVN and MVP.
// ORACLE: Commander X16 Developer Edition schematic Rev 1.1: U30 (74ACT138)
// selects I/O from A5-A15 alone; CPU pin 39 (65C816 VDA) is not connected.

#include "../support/fake_devices.h"
#include "../support/harness.h"

#include "cpu/fake6502.h"
#include "cpu/registers.h"
#include "memory.h"

#include <stdint.h>

extern struct regs regs;

#define CODE 0x0800

typedef enum { C02, C816_EMU, C816_NATIVE } cpu_t;

typedef struct {
	const char *name;
	cpu_t       cpu;
	uint8_t     code[3];
	uint8_t     x;
	bool        decimal;
	int         reads;
	int         writes;
	uint16_t    sp;        // 0: as reset
} bus_case;

static const bus_case cases[] = {
	// $EE, $0E, $0C: read, read, write at the operand.
	{ "65C02 INC abs",            C02, { 0xEE, 0x23, 0x9F }, 0x00, false, 2, 1 },
	{ "65C02 ASL abs",            C02, { 0x0E, 0x23, 0x9F }, 0x00, false, 2, 1 },
	{ "65C02 TSB abs",            C02, { 0x0C, 0x23, 0x9F }, 0x00, false, 2, 1 },
	// $AD, $8D: one access.
	{ "65C02 LDA abs",            C02, { 0xAD, 0x23, 0x9F }, 0x00, false, 1, 0 },
	{ "65C02 STA abs",            C02, { 0x8D, 0x23, 0x9F }, 0x00, false, 0, 1 },
	// $FE, $DE, $9D, $9E without a carry: the indexing cycle reads the operand.
	{ "65C02 INC abs,X",          C02, { 0xFE, 0x22, 0x9F }, 0x01, false, 3, 1 },
	{ "65C02 DEC abs,X",          C02, { 0xDE, 0x22, 0x9F }, 0x01, false, 3, 1 },
	{ "65C02 STA abs,X",          C02, { 0x9D, 0x22, 0x9F }, 0x01, false, 1, 1 },
	{ "65C02 STZ abs,X",          C02, { 0x9E, 0x22, 0x9F }, 0x01, false, 1, 1 },
	// $BD, $7E without a carry: no indexing cycle.
	{ "65C02 LDA abs,X",          C02, { 0xBD, 0x22, 0x9F }, 0x01, false, 1, 0 },
	{ "65C02 ROR abs,X",          C02, { 0x7E, 0x22, 0x9F }, 0x01, false, 2, 1 },
	// $BD, $9D with a carry: the indexing cycle re-reads the last operand byte.
	{ "65C02 LDA abs,X crossing", C02, { 0xBD, 0xFF, 0x9E }, 0x24, false, 1, 0 },
	{ "65C02 STA abs,X crossing", C02, { 0x9D, 0xFF, 0x9E }, 0x24, false, 0, 1 },
	// $6D, $ED: D=1 reads the operand again.
	{ "65C02 ADC abs, D=0",       C02, { 0x6D, 0x23, 0x9F }, 0x00, false, 1, 0 },
	{ "65C02 ADC abs, D=1",       C02, { 0x6D, 0x23, 0x9F }, 0x00, true,  2, 0 },
	{ "65C02 SBC abs, D=1",       C02, { 0xED, 0x23, 0x9F }, 0x00, true,  2, 0 },
	// $6C: pointer low, pointer high, pointer high.
	{ "65C02 JMP (abs)",          C02, { 0x6C, 0x23, 0x9F }, 0x00, false, 3, 0 },
	// $EE: E=1 writes the old value in the modify cycle, E=0 reads.
	{ "65C816 E=1 INC abs",       C816_EMU,    { 0xEE, 0x23, 0x9F }, 0x00, false, 1, 2 },
	{ "65C816 E=0 INC abs",       C816_NATIVE, { 0xEE, 0x23, 0x9F }, 0x00, false, 2, 1 },
	// $0C, $1C: E=1 does not write the old value.
	{ "65C816 E=1 TSB abs",       C816_EMU,    { 0x0C, 0x23, 0x9F }, 0x00, false, 2, 1 },
	{ "65C816 E=1 TRB abs",       C816_EMU,    { 0x1C, 0x23, 0x9F }, 0x00, false, 2, 1 },
	{ "65C816 E=0 TSB abs",       C816_NATIVE, { 0x0C, 0x23, 0x9F }, 0x00, false, 2, 1 },
	// $BD: the indexing cycle reads the uncarried address $9F23; the read is at $A023.
	{ "65C816 LDA abs,X crossing", C816_EMU,   { 0xBD, 0x80, 0x9F }, 0xA3, false, 1, 0 },
	// $60: two pulls, then a cycle at S.
	{ "65C816 E=0 RTS, S at $9F21", C816_NATIVE, { 0x60, 0x00, 0x00 }, 0x00, false, 3, 0, 0x9F21 },
	// $68: the cycle before the pull is at the program counter.
	{ "65C816 E=0 PLA, S at $9F21", C816_NATIVE, { 0x68, 0x00, 0x00 }, 0x00, false, 1, 0, 0x9F21 },
	// $22: push PBR, a cycle at the byte pushed, then push PCH and PCL.
	{ "65C816 E=0 JSL, S at $9F21", C816_NATIVE, { 0x22, 0x00, 0x10 }, 0x00, false, 1, 2, 0x9F21 },
};

static void
run(const bus_case *c)
{
	fake_devices_reset();
	memory_reset();
	reset6502(c->cpu != C02);
	if (c->cpu == C816_NATIVE) {
		regs.e = 0;
		regs.status |= FLAG_MEMORY_WIDTH | FLAG_INDEX_WIDTH;
	}
	for (int i = 0; i < 3; i++) {
		write6502((uint16_t)(CODE + i), 0, c->code[i]);
	}
	regs.pc = CODE;
	regs.xl = c->x;
	regs.a  = 0;
	if (c->sp) {
		regs.sp = c->sp;
	}
	regs.status &= (uint8_t) ~FLAG_DECIMAL;
	if (c->decimal) {
		regs.status |= FLAG_DECIMAL;
	}
	step6502();
	check_eq(fake_dev[FAKE_VERA].reads, c->reads, c->name);
	check_eq(fake_dev[FAKE_VERA].writes, c->writes, c->name);
}

// ORACLE: hwtest HW1 record $41: INC $9F23,X with X=0 over VRAM $10 $20 ...
// steps ADDR0 four times and writes $11; DEC writes $0F.
// ORACLE: VERA top.v:258-266, addr_data.v:549-552: the fetch-ahead follows the
// synchronised end of the read strobe.
static void
rmw_value(uint8_t opcode, uint8_t want, const char *name)
{
	fake_devices_reset();
	memory_reset();
	reset6502(false);
	const uint8_t code[3] = { opcode, 0x22, 0x9F };
	for (int i = 0; i < 3; i++) {
		write6502((uint16_t)(CODE + i), 0, code[i]);
	}
	regs.pc = CODE;
	regs.xl = 1;
	fake_vera_data_seq = 0x10;
	step6502();
	check_eq(fake_dev[FAKE_VERA].reads, 3, name);
	check_eq(fake_dev[FAKE_VERA].last_value, want, name);
}

static void
test_back_to_back_port_read(void)
{
	fake_devices_reset();
	fake_vera_data_seq = 0x10;
	clockticks6502 = 100;
	cpu_bus_index = 0;
	check_eq(read6502(0x9F23, 0), 0x10, "a data port read");
	check_eq(read6502(0x9F23, 0), 0x10, "the next cycle's read returns the same byte");
	clockticks6502 = 200;
	cpu_bus_index = 0;
	check_eq(read6502(0x9F23, 0), 0x12, "a later read returns the fetched byte");
	check_eq(read6502(0x9F24, 0), 0x13, "the other port keeps its own timing");
}

// One byte of a block move: the write, then two cycles at the destination.
static void
block_move(uint8_t opcode, const char *name)
{
	fake_devices_reset();
	memory_reset();
	reset6502(true);
	regs.e = 0;
	regs.status &= (uint8_t) ~(FLAG_MEMORY_WIDTH | FLAG_INDEX_WIDTH);
	write6502(CODE, 0, opcode);
	write6502(CODE + 1, 0, 0);
	write6502(CODE + 2, 0, 0);
	regs.pc = CODE;
	regs.x  = 0x0610;
	regs.y  = 0x9F23;
	regs.c  = 0;
	step6502();
	check_eq(fake_dev[FAKE_VERA].writes, 1, name);
	check_eq(fake_dev[FAKE_VERA].reads, 2, name);
	check_eq(cpu_bus_index, 7, name);
	check_eq(regs.y, opcode == 0x54 ? 0x9F24 : 0x9F22, name);
}

int
main(void)
{
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		run(&cases[i]);
	}
	rmw_value(0xFE, 0x11, "65C02 INC abs,X modifies the first read");
	rmw_value(0xDE, 0x0F, "65C02 DEC abs,X modifies the first read");
	block_move(0x54, "65C816 MVN to DATA0");
	block_move(0x44, "65C816 MVP to DATA0");
	test_back_to_back_port_read();
	return x16_test_summary("cpu_dummy_cycles");
}
