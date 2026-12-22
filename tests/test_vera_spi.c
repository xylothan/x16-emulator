// VERA's SPI port with and without a device selected.
//
// ORACLE: VERA top.v:234-235 (CTRL read), 459-471 (transfer start), spictrl.v
// (SCK divider).
// ORACLE: hwtest HW0B record $34 on VERA 49.2.0: with CTRL 0, a write sets
// busy and reads in $FF; CTRL 2 reads back as $02 and $82 while busy; a slow
// byte takes about 154 CPU cycles longer than a fast one.

#include "support/harness.h"

#include "sdcard.h"
#include "vera_spi.h"

#include <stdbool.h>
#include <stdint.h>

bool sdcard_attached = true;
static int handled;
static int selects;

void sdcard_select(bool select) { (void)select; selects++; }
uint8_t sdcard_handle(uint8_t inbyte) { (void)inbyte; handled++; return 0x42; }

#define MHZ 8

static int
cycles_until_idle(void)
{
	int n = 0;
	while ((vera_spi_read(1) & 0x80) && n < 1000) {
		vera_spi_step(MHZ, 1);
		n++;
	}
	return n;
}

static void
test_unselected_transfer(void)
{
	vera_spi_init();
	handled = 0;
	vera_spi_write(1, 0x00);
	vera_spi_write(0, 0x55);
	check_eq(vera_spi_read(1), 0x80, "a write with nothing selected sets busy");
	cycles_until_idle();
	check_eq(vera_spi_read(0), 0xFF, "and reads in $FF");
	check_eq(handled, 0, "without reaching the card");
}

static void
test_selected_transfer(void)
{
	vera_spi_init();
	handled = 0;
	vera_spi_write(1, 0x01);
	vera_spi_write(0, 0x55);
	cycles_until_idle();
	check_eq(vera_spi_read(0), 0x42, "a selected transfer reads the card");
	check_eq(handled, 1, "once");
}

static void
test_slow_bit(void)
{
	vera_spi_init();
	vera_spi_write(1, 0x02);
	check_eq(vera_spi_read(1), 0x02, "CTRL bit 1 reads back");
	vera_spi_write(0, 0xFF);
	check_eq(vera_spi_read(1), 0x82, "with busy during a transfer");
	check_eq(vera_spi_peek(1), 0x82, "and in the debugger's view");
}

static void
test_slow_timing(void)
{
	vera_spi_init();
	vera_spi_write(0, 0xFF);
	const int fast = cycles_until_idle();
	vera_spi_write(1, 0x02);
	vera_spi_write(0, 0xFF);
	const int slow = cycles_until_idle();
	check(fast <= 8, "a fast byte takes under 8 CPU cycles");
	check(slow - fast >= 150 && slow - fast <= 200, "a slow byte about 155 more");
}

static void
test_autotx_unselected(void)
{
	vera_spi_init();
	vera_spi_write(1, 0x04);
	(void)vera_spi_read(0);
	check_eq(vera_spi_read(1), 0x84, "an autotx read starts a transfer with nothing selected");
}

int
main(void)
{
	test_unselected_transfer();
	test_selected_transfer();
	test_slow_bit();
	test_slow_timing();
	test_autotx_unselected();
	return x16_test_summary("vera_spi");
}
