// The VRAM clocks the CPU's data port takes from the renderers.
//
// vram_if.v:124-127, addr_data.v:549-552, 658-690, 886-896, 947-965.

#include "video.c"

#include "support/harness.h"

static void
step_to(uint16_t y, uint16_t x)
{
	while (vga_scan_pos_y != y || vga_scan_pos_x != x) {
		video_step(25.0f, 1.0f, false);
	}
}

// Clocks a..b marked, and none either side.
static bool
marked(int a, int b)
{
	for (int c = a - 3; c <= b + 3; c++) {
		if (c >= 0 && c < VGA_SCAN_WIDTH && port_bus[c] != (c >= a && c <= b)) {
			return false;
		}
	}
	return port_bus_any;
}

static void
at(uint16_t x)
{
	video_reset();
	step_to(100, x);
}

static void
test_a_write_takes_its_clock_and_the_fetch_ahead(void)
{
	at(300);
	video_write(3, 0x55);
	check(marked(297, 298), "DATA0 write: 2 clocks");
	at(300);
	video_write(5, 1);
	video_write(4, 0x55);
	check(marked(297, 298), "DATA1 write: 2 clocks");
}

static void
test_an_address_write_takes_the_fetch_ahead(void)
{
	for (uint8_t reg = 0; reg < 3; reg++) {
		at(300);
		video_write(reg, 0x01);
		check(marked(298, 298), "ADDR write: the fetch-ahead");
	}
}

static void
test_a_read_takes_the_fetch_ahead(void)
{
	at(300);
	(void)video_read(3, false);
	check(marked(298, 298), "DATA0 read: the fetch-ahead");
	at(300);
	video_write(5, 1);
	(void)video_read(4, false);
	check(marked(298, 298), "DATA1 read: the fetch-ahead");
}

static void
test_port_1_outside_its_normal_mode_reads_without_a_fetch_ahead(void)
{
	at(300);
	video_write(5, 2 << 1);
	video_write(9, 0x02); // polygon fill
	video_write(5, (2 << 1) | 1);
	(void)video_read(4, false);
	check(!port_bus_any, "DATA1 read in polygon fill: no clocks");
}

static void
test_a_poke_takes_only_its_write(void)
{
	at(300);
	video_write(5, 2 << 1);
	video_write(9, 0x02 | 0x04); // polygon fill, 4-bit
	video_write(10, 0x01);       // 2-bit polygon
	video_write(5, (2 << 1) | 1);
	video_write(0, 0x00);        // starts the poke
	port_bus_clear();
	video_write(4, 0x00);
	check(marked(297, 297), "2-bit poke: the write only");
}

static void
test_the_debugger_takes_no_clocks(void)
{
	at(300);
	video_set_debug_write(true);
	video_write(3, 0x55);
	video_write(0, 0x01);
	video_set_debug_write(false);
	(void)video_read(3, true);
	check(!port_bus_any, "debugger accesses: no clocks");
}

static void
test_accesses_at_the_start_of_a_line_fall_before_it(void)
{
	at(1);
	video_write(3, 0x55);
	check(!port_bus_any, "dot 0: render_time_r -2 and -1");
	at(2);
	video_write(3, 0x55);
	check(marked(0, 0), "dot 1: render_time_r 0");
}

static void
test_each_line_starts_with_the_bus_free(void)
{
	at(799);
	video_write(3, 0x55);
	check(marked(796, 797), "dot 798");
	step_to(101, 1);
	check(!port_bus_any, "the next line");
}

int
main(void)
{
	test_a_write_takes_its_clock_and_the_fetch_ahead();
	test_an_address_write_takes_the_fetch_ahead();
	test_a_read_takes_the_fetch_ahead();
	test_port_1_outside_its_normal_mode_reads_without_a_fetch_ahead();
	test_a_poke_takes_only_its_write();
	test_the_debugger_takes_no_clocks();
	test_accesses_at_the_start_of_a_line_fall_before_it();
	test_each_line_starts_with_the_bus_free();
	return x16_test_summary("vera_port_bus");
}
