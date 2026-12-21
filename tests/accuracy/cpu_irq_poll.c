// Where the 65C02 takes a pending IRQ, relative to instructions that change I.
//
// ORACLE: hwtest HW1 record $43 on a W65C02S X16: with an IRQ pending, CLI and
// PLP each run one more instruction before it is taken; RTI takes it at once.
// ORACLE: hwtest HW1 record $45: WAI that waited wakes a cycle later than WAI
// that found the interrupt pending.

#include "../support/fake_devices.h"
#include "../support/harness.h"

#include "cpu/fake6502.h"
#include "cpu/registers.h"
#include "memory.h"

#include <stdint.h>

extern struct regs regs;
extern uint32_t clockticks6502;

#define CODE 0x0800

static void
load(const uint8_t *code, int n, bool i_flag)
{
	fake_devices_reset();
	memory_reset();
	reset6502(false);
	for (int i = 0; i < n; i++) {
		write6502((uint16_t)(CODE + i), 0, code[i]);
	}
	regs.pc = CODE;
	regs.sp = 0x1FF;
	if (i_flag) {
		regs.status |= FLAG_INTERRUPT;
	} else {
		regs.status &= (uint8_t)~FLAG_INTERRUPT;
	}
	cpu_irq_poll_sync();
}

// Run one instruction, then poll with the line held: true if the IRQ was taken.
static bool
step_and_poll(void)
{
	step6502();
	const uint16_t sp = regs.sp;
	irq6502();
	return regs.sp != sp;
}

static void
test_cli(void)
{
	const uint8_t code[] = { 0x58, 0xEA, 0xEA };      // CLI; NOP; NOP
	load(code, sizeof code, true);
	check(!step_and_poll(), "not taken after CLI");
	check(step_and_poll(), "taken after the next instruction");
}

static void
test_plp(void)
{
	const uint8_t code[] = { 0x28, 0xEA, 0xEA };      // PLP; NOP; NOP
	load(code, sizeof code, true);
	write6502(0x1FF, 0, 0x30);                         // I clear
	regs.sp = 0x1FE;
	check(!step_and_poll(), "not taken after PLP clearing I");
	check(step_and_poll(), "taken after the next instruction");
}

static void
test_sei(void)
{
	const uint8_t code[] = { 0x78, 0xEA };            // SEI; NOP
	load(code, sizeof code, false);
	check(step_and_poll(), "taken after SEI, which polls with I as it was");
}

static void
test_rti(void)
{
	const uint8_t code[] = { 0x40, 0xEA };            // RTI; NOP
	load(code, sizeof code, true);
	write6502(0x1FD, 0, 0x30);                         // P, I clear
	write6502(0x1FE, 0, 0x00);                         // PCL
	write6502(0x1FF, 0, 0x09);                         // PCH
	regs.sp = 0x1FC;
	check(step_and_poll(), "taken at once after RTI clearing I");
}

static void
test_wai_wake(void)
{
	const uint8_t code[] = { 0xCB, 0xEA };            // WAI; NOP
	load(code, sizeof code, true);
	step6502();
	uint32_t before = clockticks6502;
	irq6502();
	check_eq(clockticks6502 - before, 0, "WAI finding the interrupt costs nothing more");

	load(code, sizeof code, true);
	step6502();
	step6502();                                        // a cycle waiting
	before = clockticks6502;
	irq6502();
	check_eq(clockticks6502 - before, 1, "WAI that waited takes a cycle to wake");
	check_eq(regs.pc, CODE + 1, "and runs on from the next instruction");
}

int
main(void)
{
	test_cli();
	test_plp();
	test_sei();
	test_rti();
	test_wai_wake();
	return x16_test_summary("cpu_irq_poll");
}
