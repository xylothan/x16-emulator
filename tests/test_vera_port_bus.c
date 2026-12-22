// The VRAM clocks the CPU's data port takes from the renderers.
//
// vram_if.v:124-146, addr_data.v:549-552, 658-690, 886-896, 947-965.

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
		if (c >= -2 && c < VGA_SCAN_WIDTH && port_bus[c] != (c >= a && c <= b)) {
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
test_accesses_at_the_start_of_a_line(void)
{
	at(1);
	video_write(3, 0x55);
	check(marked(-2, -1), "dot 0: render_time_r -2 and -1");
	at(2);
	video_write(3, 0x55);
	check(marked(-1, 0), "dot 1: render_time_r -1 and 0");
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

// Layer l as 8x8 tiles, 64x32, map at $8000 and tiles at 0.
static void
tile_layer(int l, uint8_t bpp_log2)
{
	video_write(0x0D + 7 * l, 0x10 | bpp_log2);
	video_write(0x0E + 7 * l, 0x40);
	video_write(0x0F + 7 * l, 0x00);
}

static void
enable_layers(uint8_t mask)
{
	video_write(5, 0);
	video_write(9, 0x01 | mask);
}

static void
data0_at(uint32_t a)
{
	video_write(5, 0);
	video_write(0, a & 0xFF);
	video_write(1, (a >> 8) & 0xFF);
	video_write(2, (a >> 16) & 1);
}

static void
test_two_layers_run_past_the_line(void)
{
	video_reset();
	tile_layer(0, 0);
	tile_layer(1, 3);
	enable_layers(0x20);
	step_to(100, 1);
	check(!layer_bus_late(), "8bpp tiles alone finish");
	enable_layers(0x30);
	step_to(102, 1);
	check(layer_bus_late(), "1bpp under 8bpp tiles does not");
}

static void
test_a_layer_reads_vram_as_it_was(void)
{
	video_reset();
	const uint32_t a = 0x08010;
	step_to(99, 700);
	data0_at(a);
	step_to(100, 300);
	const uint32_t old = vram_word(a >> 2);
	video_write(3, (uint8_t)~old);
	const uint32_t now = vram_word(a >> 2);
	check(now != old, "the write lands");
	check(vram_word_at(a >> 2, 299) == old, "clock 299: before the write");
	check(vram_word_at(a >> 2, 300) == now, "clock 300: after it");
	step_to(100, 400);
	video_write(3, (uint8_t)old);
	check(vram_word_at(a >> 2, 299) == old, "two writes: before both");
	check(vram_word_at(a >> 2, 350) == now, "two writes: between them");
	step_to(101, 1);
	check(vram_log_n == 0, "the next line starts a new log");
}

static void
test_only_words_a_layer_reads_matter(void)
{
	video_reset();
	tile_layer(1, 3);
	enable_layers(0x20);
	step_to(99, 700);
	data0_at(0x08010);
	step_to(100, 300);
	video_write(3, (uint8_t)~video_ram[0x08010]);
	check(vram_log_matters(0x20), "in the map");
	check(!vram_log_matters(0x00), "layer off");
	step_to(100, 700);
	data0_at(0x18000);
	step_to(101, 300);
	video_write(3, (uint8_t)~video_ram[0x18000]);
	check(!vram_log_matters(0x20), "in neither map nor tiles");
	step_to(101, 700);
	data0_at(0x08010);
	step_to(102, 300);
	video_write(3, video_ram[0x08010]);
	check(!vram_log_matters(0x20), "nothing changed");
}

static void
test_the_debugger_logs_nothing(void)
{
	video_reset();
	step_to(100, 300);
	video_set_debug_write(true);
	video_write(3, 0x55);
	video_set_debug_write(false);
	check(vram_log_n == 0, "debugger writes: not logged");
}

// hwtest HW0C.
static void
test_the_clocks_drift(void)
{
	float x[2];
	for (int k = 0; k < 2; k++) {
		video_reset();
		clock_drift_ppm = k ? 8.0f : 0.0f;
		for (uint32_t c = 0; c < 100u * 134400; c++) {
			video_step(8.0f, 1.0f, false);
		}
		x[k] = vga_scan_pos_y * (float)VGA_SCAN_WIDTH + vga_scan_pos_x;
	}
	clock_drift_ppm = 0;
	check(x[0] == SCAN_HEIGHT * (float)VGA_SCAN_WIDTH, "0 ppm: 100 frames, the same dot");
	const float behind = SCAN_HEIGHT * (float)VGA_SCAN_WIDTH - x[1];
	check(behind > 330 && behind < 342, "8 ppm: 336 dots behind");
}

static uint8_t
scanline_at(uint16_t y, float ns, bool debug)
{
	vga_scan_pos_y = y;
	vga_scan_pos_x = ns * 0.025f;
	return video_read(8, debug);
}

// top.v:180, 240; the torn values are from hwtest HW0B and HW0C.
static void
test_scanline_read_as_it_steps(void)
{
	video_reset();
	comp_first_frame = 0;
	// Line y reads y + 1.
	check_eq(scanline_at(0x5D, 3.0f, false), 0x5F, "$5D to $5E: bit 0 falls last");
	check_eq(scanline_at(0xE3, 1.5f, false), 0xE7, "$E3 to $E4: bits 0 and 1 late");
	check_eq(scanline_at(0x0F, 1.2f, false), 0x03, "$0F to $10: bit 4 rises after 2 and 3 fall");
	check_eq(scanline_at(0x3F, 1.5f, false), 0x73, "$3F to $40: bits 4 and 5 late");
	check_eq(scanline_at(0x5D, 0.1f, false), 0x5D, "just stepped: all bits old");
	check_eq(scanline_at(0x5D, 5.1f, false), 0x5E, "5 ns on: the new line");
	check_eq(scanline_at(0x5C, 3.0f, false), 0x5D, "bit 0 alone rising: old or new, never torn");
	check_eq(scanline_at(0x5D, 3.0f, true), 0x5E, "the debugger reads the new line");
}

// 256 frames of reads, one in ten cycles.
static void
test_scanline_tears_only_with_drift(void)
{
	int torn[2] = { 0, 0 };
	for (int k = 0; k < 2; k++) {
		video_reset();
		clock_drift_ppm = k ? 8.0f : 0.0f;
		for (uint32_t c = 0; c < 256u * 13440; c++) {
			video_step(8.0f, 10.0f, false);
			torn[k] += video_read(8, false) != video_read(8, true);
		}
	}
	clock_drift_ppm = 0;
	check_eq(torn[0], 0, "0 ppm: no read comes near the step");
	check(torn[1] > 0, "8 ppm: some do");
}

int
main(void)
{
	test_a_write_takes_its_clock_and_the_fetch_ahead();
	test_an_address_write_takes_the_fetch_ahead();
	test_a_read_takes_the_fetch_ahead();
	test_a_poke_takes_only_its_write();
	test_the_debugger_takes_no_clocks();
	test_accesses_at_the_start_of_a_line();
	test_each_line_starts_with_the_bus_free();
	test_two_layers_run_past_the_line();
	test_a_layer_reads_vram_as_it_was();
	test_only_words_a_layer_reads_matter();
	test_the_debugger_logs_nothing();
	test_the_clocks_drift();
	test_scanline_read_as_it_steps();
	test_scanline_tears_only_with_drift();
	return x16_test_summary("vera_port_bus");
}
