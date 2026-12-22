// VERA's interrupt latch and mask: IEN ($9F26) and ISR ($9F27).
//
// ORACLE: B -- X16Community/vera-module Verilog, tag v48.0.1
// (6e8bea68a5a04687149e27b1b7b3726fb01405f4). `python tests/fetch_vera_rtl.py`
// retrieves the sources.

#include "support/video_fixture.h"
#include "support/harness.h"

#include "video.h"

#include <stdint.h>

#define VERA_CTRL       0x05
#define VERA_IEN        0x06
#define VERA_ISR        0x07
#define VERA_IRQLINE    0x08 // write: IRQLINE[7:0]. read: SCANLINE[7:0]
#define VERA_AUDIO_CTRL 0x1B
#define VERA_AUDIO_DATA 0x1D

#define IRQ_VSYNC  0x01
#define IRQ_LINE   0x02
#define IRQ_SPRCOL 0x04
#define IRQ_AFLOW  0x08

#define SPRITE_ATTR 0x1FC00
#define SPRITE_GFX  0x01000

// A step wider than VGA_SCAN_WIDTH (800) advances exactly one line.
static void
step_line(void)
{
	video_step(25.0f, 801.0f, false);
}

// SCAN_HEIGHT lines pass every scanline value once and return to the start.
static void
step_frame(void)
{
	for (unsigned i = 0; i < 525; i++) {
		step_line();
	}
}

static uint8_t
read_isr(void)
{
	return video_read(VERA_ISR, false);
}

static uint8_t
read_ien(void)
{
	return video_read(VERA_IEN, false);
}

// top.v:530-537
//     irq_enable_audio_fifo_low_r   <= 0;
//     irq_enable_vsync_r            <= 0;
//     irq_enable_line_r             <= 0;
//     irq_enable_sprite_collision_r <= 0;
//     irq_status_vsync_r            <= 0;
//     irq_status_line_r             <= 0;
//     irq_status_sprite_collision_r <= 0;
//     irq_line_r                    <= 0;
static void
test_reset_clears_the_enables_the_latches_and_irqline(void)
{
	video_reset();
	video_write(VERA_IEN, 0x0F);
	video_write(VERA_IRQLINE, 100);
	step_frame();
	check((read_isr() & (IRQ_VSYNC | IRQ_LINE)) != 0, "the frame left something to clear");

	video_reset();
	check_eq(read_ien() & 0x0F, 0, "reset clears the four enables");
	check_eq(read_isr() & 0x07, 0, "reset clears the three status latches");

	uint16_t line = 0xFFFF;
	video_get_irq_state(NULL, NULL, &line);
	check_eq(line, 0, "reset clears IRQLINE");
}

// top.v:335-336
//     if (do_write && access_addr == 5'h05) begin
//         fpga_reconfigure_next = write_data[7];
// CTRL bit 7 reaches the reset block above.
static void
test_ctrl_bit_7_resets_the_irq_registers(void)
{
	video_reset();
	video_write(VERA_IEN, 0x0F);
	step_frame();
	check((read_isr() & IRQ_VSYNC) != 0, "VSYNC was latched before the reset");

	video_write(VERA_CTRL, 0x80);
	check_eq(read_ien() & 0x0F, 0, "CTRL bit 7 clears the enables");
	check_eq(read_isr() & 0x07, 0, "CTRL bit 7 clears the status latches");
}

// top.v:432-438
//     if (do_write && access_addr == 5'h06) begin
//         irq_line_next[8]                 = write_data[7];
//         irq_enable_audio_fifo_low_next   = write_data[3];
//         irq_enable_sprite_collision_next = write_data[2];
//         irq_enable_line_next             = write_data[1];
//         irq_enable_vsync_next            = write_data[0];
//     end
//
// top.v:178
//     5'h06: rddata = {irq_line_r[8], scanline[8], 2'b0, irq_enable_audio_fifo_low_r, irq_enable_sprite_collision_r, irq_enable_line_r, irq_enable_vsync_r};
static void
test_ien_stores_four_enables_and_nothing_else(void)
{
	video_reset();

	for (unsigned bit = 0; bit < 4; bit++) {
		video_write(VERA_IEN, (uint8_t)(1u << bit));
		check_eq(read_ien() & 0x0F, 1u << bit, "each enable bit round-trips on its own");
	}

	// Bits 5 and 4 are 2'b0 in the read and have no target in the write.
	video_write(VERA_IEN, 0x30);
	check_eq(read_ien() & 0x3F, 0, "IEN bits 5 and 4 store nothing");

	// A fifth stored bit would be masked on read; top.v:434-437 assign four flops.
	uint8_t stored = 0xFF;
	video_get_irq_state(&stored, NULL, NULL);
	check_eq(stored, 0, "and reach no enable register behind it");

	video_write(VERA_IEN, 0xFF);
	check_eq(read_ien() & 0x3F, 0x0F, "and read zero even when written as ones");

	video_get_irq_state(&stored, NULL, NULL);
	check_eq(stored, 0x0Fu, "with only the four enables stored");
}

// Bit 6 reads scanline[8], live, with no write target.
static void
test_ien_bit_6_reports_the_scanline(void)
{
	video_reset();
	video_write(VERA_IEN, 0x00);

	check_eq(read_ien() & 0x40, 0, "bit 6 is clear while the scanline MSB is");
	check_eq(video_read(VERA_IRQLINE, false), 0, "with $9F28 reporting the low byte");

	for (unsigned i = 0; i < 256; i++) {
		step_line();
	}

	check_eq(read_ien() & 0x40, 0x40, "bit 6 follows the scanline MSB");
	check_eq(video_read(VERA_IRQLINE, false), 0, "as the low byte wraps to zero");
}

// top.v:445-447
//     if (do_write && access_addr == 5'h08) begin
//         irq_line_next[7:0] = write_data;
//     end
// bit 8 arrives from IEN at top.v:433
static void
test_irqline_spans_ien_bit_7_and_9f28(void)
{
	uint16_t line;

	video_reset();
	video_write(VERA_IRQLINE, 0x55);
	video_get_irq_state(NULL, NULL, &line);
	check_eq(line, 0x055, "$9F28 writes the low eight bits");

	video_write(VERA_IEN, 0x80);
	video_get_irq_state(NULL, NULL, &line);
	check_eq(line, 0x155, "IEN bit 7 writes bit 8 and leaves the low byte");
	check_eq(read_ien() & 0x80, 0x80, "and reads back from IRQLINE, not from an enable");

	video_write(VERA_IEN, 0x0F);
	video_get_irq_state(NULL, NULL, &line);
	check_eq(line, 0x055, "so setting the enables clears bit 8 with them");
}

// top.v:439-444
//     if (do_write && access_addr == 5'h07) begin
//         // Clear status bits
//         irq_status_sprite_collision_next = irq_status_sprite_collision_r & !write_data[2];
//         irq_status_line_next             = irq_status_line_r             & !write_data[1];
//         irq_status_vsync_next            = irq_status_vsync_r            & !write_data[0];
//     end
static void
test_isr_latches_are_cleared_by_writing_one(void)
{
	video_reset();
	video_write(VERA_IRQLINE, 100);
	step_frame();

	// Exact rather than masked: a frame with no sprites must latch VSYNC and
	// LINE and nothing else, over AFLOW live from the empty FIFO.
	check_eq(read_isr(), IRQ_VSYNC | IRQ_LINE | IRQ_AFLOW, "a frame latches VSYNC and LINE");

	video_write(VERA_ISR, 0x00);
	check_eq(read_isr(), IRQ_VSYNC | IRQ_LINE | IRQ_AFLOW, "writing zero clears nothing");

	video_write(VERA_ISR, IRQ_LINE);
	check_eq(read_isr(), IRQ_VSYNC | IRQ_AFLOW, "writing one bit clears only that bit");

	// The latch holds until it is written, not until the next line.
	step_line();
	step_line();
	check_eq(read_isr(), IRQ_VSYNC | IRQ_AFLOW, "the remaining latch survives more scanlines");

	video_write(VERA_ISR, IRQ_VSYNC);
	check_eq(read_isr(), IRQ_AFLOW, "and clears when its own bit is written");
}

// top.v:179 takes bit 3 from a wire, and the write above has no clause for it.
//     5'h07: rddata = {sprite_collisions,   audio_fifo_low,              irq_status_sprite_collision_r, irq_status_line_r, irq_status_vsync_r};
//
// audio_fifo.v:24,28
//     wire [11:0] fifo_count = wridx_r - rdidx_r;
//     assign almost_empty = fifo_count < 12'd1024;
static void
test_aflow_is_live_and_cannot_be_written_away(void)
{
	video_reset();
	check_eq(read_isr() & IRQ_AFLOW, IRQ_AFLOW, "an empty FIFO reads as AFLOW");

	video_write(VERA_ISR, 0xFF);
	check_eq(read_isr() & IRQ_AFLOW, IRQ_AFLOW, "which a write of $FF does not clear");

	for (unsigned i = 0; i < 1023; i++) {
		video_write(VERA_AUDIO_DATA, 0x40);
	}
	check_eq(read_isr() & IRQ_AFLOW, IRQ_AFLOW, "1023 bytes is still below the mark");

	video_write(VERA_AUDIO_DATA, 0x40);
	check_eq(read_isr() & IRQ_AFLOW, 0, "1024 clears it with no write to ISR at all");

	// $9F3B bit 7 empties the FIFO, so the bit returns without ISR being
	// touched in either direction.
	video_write(VERA_AUDIO_CTRL, 0x80);
	check_eq(read_isr() & IRQ_AFLOW, IRQ_AFLOW, "and emptying the FIFO brings it back");
}

// top.v:1198-1201
//     wire [3:0] irq_enable = {irq_enable_audio_fifo_low_r, irq_enable_sprite_collision_r, irq_enable_line_r, irq_enable_vsync_r};
//     wire [3:0] irq_status = {audio_fifo_low,              irq_status_sprite_collision_r, irq_status_line_r, irq_status_vsync_r};
//
//     assign extbus_irq_n = (irq_status & irq_enable) == 0;
static void
test_the_irq_line_is_status_and_enable(void)
{
	video_reset();

	// AFLOW is set throughout.
	check_eq(read_isr() & IRQ_AFLOW, IRQ_AFLOW, "AFLOW is set");
	check(!video_get_irq_out(), "a status bit with no enable does not assert");

	video_write(VERA_IEN, IRQ_AFLOW);
	check(video_get_irq_out(), "enabling that source asserts it");

	video_write(VERA_IEN, IRQ_VSYNC);
	check(!video_get_irq_out(), "a different enable does not");

	step_frame();
	check(video_get_irq_out(), "a latch against its own enable asserts it");

	video_write(VERA_ISR, IRQ_VSYNC);
	check(!video_get_irq_out(), "and clearing that latch releases it");
}

// top.v:178-179 reads have no side effect; only the write at top.v:439-444 clears.
static void
test_reading_the_status_does_not_clear_it(void)
{
	const uint8_t want = IRQ_VSYNC | IRQ_LINE | IRQ_AFLOW;

	video_reset();
	video_write(VERA_IEN, 0x0D);
	step_frame();
	check_eq(read_isr(), want, "the frame latched VSYNC and LINE");

	check_eq(video_read(VERA_ISR, false), want, "a second real read reports the same");
	check_eq(video_read(VERA_ISR, true), want, "and so does a debug read");
	check_eq(read_isr(), want, "with the latches still set after both");

	uint8_t dbg_ien = 0;
	uint8_t dbg_isr = 0;
	video_get_irq_state(&dbg_ien, &dbg_isr, NULL);
	check_eq(dbg_isr, want, "the debugger's own accessor agrees");
	check_eq(dbg_ien, 0x0Du, "as does its view of the enables");
	check_eq(read_isr(), want, "and reading through it clears nothing either");
}

// ─── Sprite collision, ISR bits 7:4 ─────────────────────────────────────────
// The nibble belongs to the sprite renderer; the ISR write path cannot reach it.
//
// sprite_renderer.v:37
//     assign collisions = frame_collision_mask_r;
//
// sprite_renderer.v:400-403
//     if (frame_done) begin
//         sprcol_irq                = (cur_collision_mask_r != 4'b0);
//         frame_collision_mask_next = cur_collision_mask_r;
//         cur_collision_mask_next   = 4'b0;
//     end

// Index-1 pixels: collisions are recorded for non-transparent pixels only.
static void
fill_sprite_graphics(void)
{
	for (unsigned i = 0; i < 16 * 8; i++) {
		video_space_write(SPRITE_GFX + i, 0x11);
	}
}

// Byte 6: collision mask bits 7:4, z-depth bits 3:2; z-depth 0 is not drawn.
static void
place_sprite(unsigned n, uint8_t mask, uint8_t zdepth)
{
	const uint32_t attr = SPRITE_ATTR + n * 8;

	video_space_write(attr + 0, SPRITE_GFX >> 5);                  // address 12:5
	video_space_write(attr + 1, 0x00);                             // 4bpp, address 16:13
	video_space_write(attr + 2, 0x00);                             // X
	video_space_write(attr + 3, 0x00);
	video_space_write(attr + 4, 0x00);                             // Y
	video_space_write(attr + 5, 0x00);
	video_space_write(attr + 6, (uint8_t)(mask | (zdepth << 2)));
	video_space_write(attr + 7, 0x50);                             // 16x16, palette offset 0
}

// Two sprites on the same pixels; the reported collision is the AND of the masks.
static void
arm_two_sprites(uint8_t mask_a, uint8_t mask_b, uint8_t zdepth_b)
{
	video_reset();
	fill_sprite_graphics();
	place_sprite(0, mask_a, 1);
	place_sprite(1, mask_b, zdepth_b);

	video_write(VERA_CTRL, 0x00);
	video_write(0x09, 0x41); // DCSEL 0, $9F29: sprites on, VGA output
}

static void
test_a_collision_latches_the_status_and_the_nibble(void)
{
	arm_two_sprites(0x70, 0xD0, 1);
	step_frame();

	check_eq(read_isr() & 0xF0, 0x50, "the nibble reports the masks the sprites share");
	check_eq(read_isr() & IRQ_SPRCOL, IRQ_SPRCOL, "and the collision status latches with it");
}

// Assigned at frame_done: the nibble is the frame just ended; status is a latch.
static void
test_the_nibble_is_replaced_each_frame_while_the_latch_holds(void)
{
	arm_two_sprites(0x70, 0xD0, 1);
	step_frame();
	check_eq(read_isr() & 0xF0, 0x50, "a collision in the first frame");

	// Remove the second sprite so the next frame collides with nothing. The
	// write lands in blanking: sprite_renderer.v:171-176 reads a line's
	// attributes during the line before it.
	for (unsigned i = 0; i < 490; i++) {
		step_line();
	}
	place_sprite(1, 0xD0, 0);
	step_frame();

	check_eq(read_isr() & 0xF0, 0x00, "a frame without one replaces the nibble with zero");
	check_eq(read_isr() & IRQ_SPRCOL, IRQ_SPRCOL, "while the status latch holds until written");
}

// top.v:441 clears the status latch and nothing beside it:
//     irq_status_sprite_collision_next = irq_status_sprite_collision_r & !write_data[2];
static void
test_clearing_the_status_leaves_the_nibble(void)
{
	arm_two_sprites(0x70, 0xD0, 1);
	step_frame();

	video_write(VERA_ISR, IRQ_SPRCOL);
	check_eq(read_isr() & IRQ_SPRCOL, 0, "the collision status clears when written");
	check_eq(read_isr() & 0xF0, 0x50, "leaving the nibble it was reported with");

	// The ISR write has no clause for the nibble.
	arm_two_sprites(0x70, 0xD0, 1);
	step_frame();
	video_write(VERA_ISR, 0xFF);
	check_eq(read_isr() & 0xF0, 0x50,
	         "a write of $FF acknowledges the latches without disturbing the nibble");
}

// sprite_renderer.v:326-328
//     wire [3:0] collision =
//         linebuf_idx_r < 'd640 &&
//         (!pixel_is_transparent && sprite_collision_mask_r != 4'b0) ? (linebuf_rddata[15:12] & sprite_collision_mask_r) : 4'b0;
//
// The mask is used directly.
static void
test_masks_collide_only_where_they_overlap(void)
{
	arm_two_sprites(0x30, 0xC0, 1);
	step_frame();

	check_eq(read_isr() & 0xF0, 0x00, "disjoint masks do not collide");
	check_eq(read_isr() & IRQ_SPRCOL, 0, "and raise no collision status");
}

// top.v:1199 builds irq_status from four bits, and the nibble is not among
// them:
//     wire [3:0] irq_status = {audio_fifo_low, irq_status_sprite_collision_r, irq_status_line_r, irq_status_vsync_r};
static void
test_the_nibble_cannot_raise_the_interrupt_line(void)
{
	arm_two_sprites(0x70, 0xD0, 1);
	step_frame();

	video_write(VERA_ISR, IRQ_VSYNC | IRQ_LINE | IRQ_SPRCOL);
	for (unsigned i = 0; i < 1024; i++) {
		video_write(VERA_AUDIO_DATA, 0x40);
	}
	check_eq(read_isr(), 0x50, "with every latch cleared only the nibble is left");

	// IEN has no bit for the nibble.
	video_write(VERA_IEN, 0xFF);
	check(!video_get_irq_out(), "which no enable can turn into an interrupt");
}

// A line interrupt on line 4, from reset.
static void
arm_line_irq(void)
{
	video_reset();
	video_write(VERA_IRQLINE, 4);
	video_write(VERA_IEN, IRQ_LINE);
}

static void
run_cycles(unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		video_step(8.0f, 1.0f, false);
	}
}

static unsigned
cpu_cycles_to_line_irq(void)
{
	arm_line_irq();
	unsigned k = 0;
	while (!video_get_irq_out() && k < 10000) {
		video_step(8.0f, 1.0f, false);
		k++;
	}
	return k;
}

// The 65C02 decides in an instruction's penultimate cycle (hwtest HW5 records
// $80 and $81).
static void
test_the_cpu_sees_the_line_two_cycles_after_it_asserts(void)
{
	const unsigned k = cpu_cycles_to_line_irq();
	check(k > 0 && k < 10000, "the line interrupt asserts");

	// A step starting 3 cycles before it asserts.
	arm_line_irq();
	run_cycles(k - 3);
	check(!video_irq_line(4), "a step ending a cycle after it asserts does not see it");
	video_step_rest(8.0f, 4);

	arm_line_irq();
	run_cycles(k - 3);
	check(video_irq_line(5), "a step ending two cycles after does");
	video_step_rest(8.0f, 5);

	arm_line_irq();
	unsigned first = 0;
	for (unsigned i = 0; i < k + 4; i++) {
		if (video_irq_line(1) && !first) {
			first = i;
		}
		video_step_rest(8.0f, 1);
	}
	check_eq(first, k + 1, "one-cycle steps see it two cycles after it asserts");
}

// STA abs: the write is in the fourth cycle.
static void
store_step(uint8_t reg, uint8_t value)
{
	video_catch_up(3);
	video_write(reg, value);
	video_irq_line(4);
	video_step_rest(8.0f, 4);
}

static void
assert_line_irq(void)
{
	cpu_cycles_to_line_irq();
	check(video_get_irq_out(), "the line interrupt is asserted");
}

// top.v:258-266 synchronises the write; hwtest HW13 records $DA and $DB.
static void
test_a_released_line_reads_asserted_for_a_wai_straight_after(void)
{
	assert_line_irq();
	store_step(VERA_ISR, IRQ_LINE);
	check(!video_get_irq_out(), "the store clears the status");
	check(video_irq_line(3), "WAI straight after the store sees the line");
	video_step_rest(8.0f, 3);
	check(!video_irq_line(1), "and a wait after it does not");
	video_step_rest(8.0f, 1);

	assert_line_irq();
	store_step(VERA_ISR, IRQ_LINE);
	video_irq_line(2);
	video_step_rest(8.0f, 2);
	check(!video_irq_line(3), "WAI two cycles later does not");
	video_step_rest(8.0f, 3);

	assert_line_irq();
	store_step(VERA_ISR, IRQ_LINE);
	check(!video_irq_line(4), "nor does a four-cycle instruction");
	video_step_rest(8.0f, 4);

	assert_line_irq();
	store_step(VERA_IEN, 0);
	check(video_irq_line(3), "a store to IEN releases it as late");
	video_step_rest(8.0f, 3);

	video_reset();
	store_step(VERA_ISR, IRQ_LINE);
	check(!video_irq_line(3), "a store that releases nothing asserts nothing");
	video_step_rest(8.0f, 3);

	assert_line_irq();
	video_set_debug_write(true);
	store_step(VERA_ISR, IRQ_LINE);
	video_set_debug_write(false);
	check(!video_irq_line(3), "a debugger's write releases it at once");
	video_step_rest(8.0f, 3);
}

int
main(void)
{
	test_reset_clears_the_enables_the_latches_and_irqline();
	test_ctrl_bit_7_resets_the_irq_registers();
	test_ien_stores_four_enables_and_nothing_else();
	test_ien_bit_6_reports_the_scanline();
	test_irqline_spans_ien_bit_7_and_9f28();
	test_isr_latches_are_cleared_by_writing_one();
	test_aflow_is_live_and_cannot_be_written_away();
	test_the_irq_line_is_status_and_enable();
	test_reading_the_status_does_not_clear_it();
	test_a_collision_latches_the_status_and_the_nibble();
	test_the_nibble_is_replaced_each_frame_while_the_latch_holds();
	test_clearing_the_status_leaves_the_nibble();
	test_masks_collide_only_where_they_overlap();
	test_the_nibble_cannot_raise_the_interrupt_line();
	test_the_cpu_sees_the_line_two_cycles_after_it_asserts();
	test_a_released_line_reads_asserted_for_a_wai_straight_after();
	return x16_test_summary("vera_irq");
}
