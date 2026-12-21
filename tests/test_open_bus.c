// Open bus: an address nothing drives reads as the last value on the data bus.
//
// Hardware (hwtest HW0B/HW1, VERA 49.2.0, W65C02S): $9F60-$9FFF with the
// slots empty read $9F after LDA abs (the operand's high byte), $9E after a
// page-crossing LDA $9EFF,X or LDA (zp),Y through $9EFF. The YM's even
// addresses read $FF with $9E on the bus (hwtest HW6 record $61).

#include "support/fake_devices.h"
#include "support/harness.h"

#include "memory.h"
#include "cpu/fake6502.h"

extern struct regs regs;

static void
test_last_read_value(void)
{
	fake_devices_reset();
	write6502(0x0400, 0, 0x5A);
	(void)read6502(0x0400, 0);
	check_eq(read6502(0x9F60, 0), 0x5A, "an empty slot reads the last value read");
	check_eq(read6502(0x9FFF, 0), 0x5A, "and keeps reading it");
}

static void
test_last_write_value(void)
{
	fake_devices_reset();
	write6502(0x0400, 0, 0xC3);
	check_eq(read6502(0x9F80, 0), 0xC3, "an empty slot reads the last value written");
}

static void
test_dummy_read_drives_bus(void)
{
	fake_devices_reset();
	write6502(0x0401, 0, 0x9E);
	write6502(0x0402, 0, 0x11);
	dummy6502(0x0401, 0, false, 0);
	check_eq(memory_bus_value(), 0x9E, "a dummy read of RAM leaves its value on the bus");
	check_eq(read6502(0x9FA0, 0), 0x9E, "which an empty slot then returns");
}

static void
test_debug_read_leaves_bus(void)
{
	fake_devices_reset();
	write6502(0x0400, 0, 0x77);
	(void)debug_read6502(0x0500, 0, USE_CURRENT_X16_BANK);
	check_eq(memory_bus_value(), 0x77, "a debug read does not touch the bus");
	check_eq(debug_read6502(0x9FC0, 0, USE_CURRENT_X16_BANK), 0x77, "and sees the same open-bus value");
}

static void
test_ym_even_address_reads_ff(void)
{
	fake_devices_reset();
	write6502(0x0400, 0, 0x9E);
	(void)read6502(0x0400, 0);
	check_eq(read6502(0x9F40, 0), 0xFF, "the YM address port reads $FF");
	check_eq(read6502(0x9F42, 0), 0xFF, "as does its alias");
}

int
main(void)
{
	test_last_read_value();
	test_last_write_value();
	test_dummy_read_drives_bus();
	test_debug_read_leaves_bus();
	test_ym_even_address_reads_ff();
	return x16_test_summary("open_bus");
}
