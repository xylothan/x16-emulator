// VIA 1 port A as the I2C bus: the clock line the CPU reads, and when the bus
// sees a write.
//
// ORACLE: x16-smc r48.0.0 (0a2684d) smc_wire.cpp: the SMC's USI drives SCL
// low through its own pin (hwtest HW7B-HW7D read it low after the VIA lets
// go). W65C22S datasheet: PA reads the pin where DDRA is 0. hwtest HW7E $F0:
// PA2-PA3, the pad latch and clock, read back as driven.
//
// NOT COVERED: PA2-PA3 released (HW7E kept them driven).

#include "support/harness.h"

#include "i2c.h"
#include "via.h"

#include <stdbool.h>
#include <stdint.h>

extern int via_fixture_i2c_steps;
extern int via_fixture_i2c_clk_seen;
extern bool via_fixture_scl_held;

#define VIA_PA   1
#define VIA_DDRA 3
#define SCL      0x02
#define PADPINS  0x0C

extern uint8_t Joystick_data;

static void
test_scl_reads_low_while_the_smc_holds_it(void)
{
	via1_init();
	via_fixture_scl_held = false;
	via1_write(VIA_DDRA, 0x00);
	check_eq(via1_read(VIA_PA, false) & SCL, SCL, "released: the pull-up");
	via_fixture_scl_held = true;
	check_eq(via1_read(VIA_PA, false) & SCL, 0, "released, the SMC holding it: low");
	via1_write(VIA_DDRA, SCL);
	check_eq(via1_read(VIA_PA, false) & SCL, 0, "driven low by the VIA");
	via_fixture_scl_held = false;
	via1_write(VIA_DDRA, 0x00);
}

static void
test_a_ddra_write_reaches_the_bus_at_once(void)
{
	via1_init();
	via1_write(VIA_DDRA, 0x00);
	via1_write(VIA_DDRA, SCL);
	check_eq(via_fixture_i2c_clk_seen, 0, "the fall is seen at the write's cycle");
	via1_write(VIA_DDRA, 0x00);
	check_eq(via_fixture_i2c_clk_seen, 1, "and the rise");
}

static void
test_the_pad_pins_read_back(void)
{
	via1_init();
	Joystick_data = 0;
	via1_write(VIA_DDRA, PADPINS);
	for (uint8_t v = 0; v <= PADPINS; v += 4) {
		via1_write(VIA_PA, v);
		check_eq(via1_read(VIA_PA, false) & PADPINS, v, "driven: the value written");
	}
	via1_write(VIA_PA, 0x00);
	via1_write(VIA_DDRA, 0x00);
}

int
main(void)
{
	test_scl_reads_low_while_the_smc_holds_it();
	test_a_ddra_write_reaches_the_bus_at_once();
	test_the_pad_pins_read_back();
	return x16_test_summary("via_ports");
}
