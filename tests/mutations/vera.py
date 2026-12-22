"""Mutations for VERA video, PSG and PCM."""

MUTATIONS = [
    {
        "name": "PCM FIFO accepts one byte too many",
        "file": "src/vera_pcm.c",
        # audio_fifo.v:27  assign full = (wridx_next == rdidx_r);
        # The ring stores one fewer than its 4096 cells; off by one reads a full FIFO as empty.
        "find": "if (fs.cnt < PCM_FIFO_SIZE - 1) {",
        "into": "if (fs.cnt <= PCM_FIFO_SIZE - 1) {",
        "count": 1,
        "caught_by": ["vera_pcm"],
    },
    {
        "name": "PCM almost-empty boundary is off by one",
        "file": "src/vera_pcm.c",
        # audio_fifo.v:28  assign almost_empty = fifo_count < 12'd1024;
        # Drives the AFLOW interrupt.
        "find": "return f.cnt < 1024;",
        "into": "return f.cnt <= 1024;",
        "count": 1,
        "caught_by": ["vera_pcm"],
    },
    {
        "name": "PCM almost-empty shortcut is off by one",
        "file": "src/vera_pcm.c",
        # audio_fifo.v:28
        "find": "if (fs.cnt < 1024) {",
        "into": "if (fs.cnt <= 1024) {",
        "count": 1,
        "caught_by": ["vera_pcm"],
    },
    # No AUDIO_RATE fold mutation: top.v:481 stores raw; recorded as a divergence.
    {
        "name": "VERA debug read clears the FX accumulator",
        "file": "src/video.c",
        "find": "if (!debugOn) fx_mult_accumulator = 0;",
        "into": "fx_mult_accumulator = 0;",
        "count": 1,
        "caught_by": ["vera_debug_read"],
    },
    {
        "name": "VERA DCSEL is truncated to four bits",
        "file": "src/video.c",
        # top.v:89 declares dc_select_r as [5:0] and top.v:337 fills it from
        # write_data[6:1]. Narrowing it silently aliases the high banks onto
        # the low ones.
        "find": "io_dcsel = (value >> 1) & 0x3f;",
        "into": "io_dcsel = (value >> 1) & 0x0f;",
        "count": 1,
        "caught_by": ["vera_regbank"],
    },
    {
        "name": "VERA address increment uses a power-of-two step",
        "file": "src/video.c",
        # addr_data.v:193 gives 40 for code 0x0B. The non-power-of-two steps
        # The non-power-of-two steps let a program walk tile rows.
        "find": "\t40,  -40,",
        "into": "\t48,  -48,",
        "count": 1,
        "caught_by": ["vera_video"],
    },
    {
        "name": "VERA reads the increment from the wrong bits of ADDRx_H",
        "file": "src/video.c",
        # video.c:2796. Bits 7:3 are the decrement flag and increment code;
        # shifting by one more drops the decrement bit entirely.
        "find": "io_inc[io_addrsel]  = value >> 3;",
        "into": "io_inc[io_addrsel]  = value >> 4;",
        "count": 1,
        "caught_by": ["vera_video"],
    },
    {
        "name": "PSG sawtooth loses its pulse-width shaping",
        "file": "src/vera_psg.c",
        # R47 form. psg.v:163 (R48) XORs the saw with the inverted pulse width.
        "find": "case WF_SAWTOOTH: v = (ch->phase >> 11) ^ ((pw ^ 0x3f) & 0x3f); break;",
        "into": "case WF_SAWTOOTH: v = (ch->phase >> 11); break;",
        "count": 1,
        "caught_by": ["vera_psg"],
    },
    {
        "name": "PSG voices keep running while silenced",
        "file": "src/vera_psg.c",
        # psg.v:140 holds a voice at phase zero unless a side is enabled, so
        # unmuting restarts the waveform rather than resuming it.
        "find": "uint32_t new_phase = (ch_left || ch_right) ? ((ch->phase + freq) & 0x1FFFF) : 0;",
        "into": "uint32_t new_phase = ((ch->phase + freq) & 0x1FFFF);",
        "count": 1,
        "caught_by": ["vera_psg"],
    },
    {
        "name": "PSG noise LFSR loses a tap",
        "file": "src/vera_psg.c",
        # psg.v:128 taps 1, 2, 4 and 15. A wrong tap set still sounds like
        # noise, so only the exact sequence catches it.
        "find": "(((noise_state >> 1) ^ (noise_state >> 2) ^ (noise_state >> 4) ^ (noise_state >> 15)) & 1)",
        "into": "(((noise_state >> 1) ^ (noise_state >> 2) ^ (noise_state >> 15)) & 1)",
        "count": 1,
        "caught_by": ["vera_psg"],
    },
    {
        "name": "PSG waveform is decoded from the wrong bits",
        "file": "src/vera_psg.c",
        # psg.v:44 cur_waveform = cur_channel_attr_r[31:30], the top two bits
        # of the fourth attribute byte.
        "find": "const uint8_t  waveform = b[3] >> 6;",
        "into": "const uint8_t  waveform = (b[3] >> 5) & 3;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "PSG noise LFSR steps once per voice",
        "file": "src/vera_psg.c",
        # VERA 49.0.6 bitstream: one step per sample, shared by every voice.
        "find": "\t\tstruct channel *ch = &channels[i];\n\n\t\t// The bytes",
        "into": "\t\tstruct channel *ch = &channels[i];\n\t\tif (i) step_noise();\n\n\t\t// The bytes",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "PSG pulse is formed from the updated phase",
        "file": "src/vera_psg.c",
        # psg.v:160 signal_pw compares cur_phase, before this sample's add.
        "find": "case WF_PULSE: v = ((ch->phase >> 10) > pw)",
        "into": "case WF_PULSE: v = ((((ch->phase + freq) & 0x1FFFF) >> 10) > pw)",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "PSG render reads the registers as they are when it is computed",
        "file": "src/vera_psg.c",
        # audio_psg_scan.vec: the scan reads byte b of voice c at 6c + b - 2.
        "find": "b[k] = (held_mask[0] >> reg & 1) ? held[0][reg] : reg_shadow[reg];",
        "into": "b[k] = reg_shadow[reg];",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "PSG scan misses a write landing on its read",
        "file": "src/vera_psg.c",
        # audio_psg_scan.vec
        "find": "if (clocks && (int)clocks > read + 512 * k && !(held_mask[k] & bit)) {",
        "into": "if (clocks && (int)clocks >= read + 512 * k && !(held_mask[k] & bit)) {",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "PSG scan reads each byte a clock late",
        "file": "src/vera_psg.c",
        # audio_psg_scan.vec
        "find": "const int read = 6 * (reg / 4) + (reg & 3) - 2;",
        "into": "const int read = 6 * (reg / 4) + (reg & 3) - 1;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "PSG write just before next_sample reaches that render",
        "file": "src/vera_psg.c",
        # audio_psg_scan.vec: voice 0 FREQ L is read at -2, FREQ H at -1.
        "find": "for (int k = 0; k < 2; k++) {\n\t\tif (clocks &&",
        "into": "for (int k = 0; k < 1; k++) {\n\t\tif (clocks &&",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "PSG holds a write while nothing renders",
        "file": "src/vera_psg.c",
        "find": "if (clocks && (int)clocks > read",
        "into": "if ((int)clocks > read",
        "count": 1,
        "caught_by": ["vera_psg"],
    },
    {
        "name": "PSG keeps the bytes held for a render a version 2 state computed",
        "file": "src/vera_psg.c",
        "find": "\t\tstep_noise();\n\t\tnext_scan();\n\t\treturn;",
        "into": "\t\tstep_noise();\n\t\treturn;",
        "count": 1,
        "caught_by": ["psg_state"],
    },
    {
        "name": "PSG state loses the bytes held for the scan",
        "file": "src/vera_psg.c",
        "find": "\t\t\tss_get(r, held[k], sizeof held[k]);",
        "into": "\t\t\tss_get(r, held[k], sizeof held[k]);\n\t\t\tmemset(held[k], 0, sizeof held[k]);",
        "count": 1,
        "caught_by": ["psg_state"],
    },
    {
        "name": "PSG version 2 state computes its last render again",
        "file": "src/vera_psg.c",
        "find": "ahead = version >= 3 ? ss_get_bool(r) : true;",
        "into": "ahead = version >= 3 ? ss_get_bool(r) : false;",
        "count": 1,
        "caught_by": ["psg_state"],
    },
    {
        "name": "PCM fetch sees a write landed before the render a clock late",
        "file": "src/vera_pcm.c",
        # pcm.v:110-169 checks the FIFO from 2 clocks before the render; a write is seen from the clock it lands.
        "find": "hidden += f->late[i] > f->x;",
        "into": "hidden += f->late[i] >= f->x;",
        "count": 1,
        "caught_by": ["vera_pcm", "vera_accuracy"],
    },
    {
        "name": "PCM fetch sees a write made during it a clock late",
        "file": "src/vera_pcm.c",
        # pcm.v:110-169, audio_fifo.v:37-40
        "find": "fetch_run(&fs, fetch_until(clocks));\n\tif (fs.cnt < PCM_FIFO_SIZE - 1) {",
        "into": "fetch_run(&fs, fetch_until(clocks) + 1);\n\tif (fs.cnt < PCM_FIFO_SIZE - 1) {",
        "count": 1,
        "caught_by": ["vera_pcm", "vera_accuracy"],
    },
    {
        "name": "PCM mode is seen with the FIFO, not a clock before",
        "file": "src/vera_pcm.c",
        # top.v:474-477 registers the mode a clock before the FIFO write takes effect.
        "find": "fetch_run(&fs, until - 1);\n\tctrl = val & 0x3F;",
        "into": "fetch_run(&fs, until);\n\tctrl = val & 0x3F;",
        "count": 1,
        "caught_by": ["vera_pcm", "vera_accuracy"],
    },
    {
        "name": "PCM rate written just before a render reaches its step",
        "file": "src/vera_pcm.c",
        # pcm.v:62-71 steps the accumulator 3 clocks before the render.
        "find": "if (late(clocks)) {\n\t\trate_late = true;",
        "into": "if (0) {\n\t\trate_late = true;",
        "count": 1,
        "caught_by": ["vera_pcm", "vera_accuracy"],
    },
    {
        "name": "PCM late window starts a clock early",
        "file": "src/vera_pcm.c",
        # pcm.v:110-169
        "find": "return clocks > PCM_FIFO_LATE;",
        "into": "return clocks >= PCM_FIFO_LATE;",
        "count": 1,
        "caught_by": ["vera_pcm", "vera_accuracy"],
    },
    {
        "name": "PCM drops the clocks of writes made before the render",
        "file": "src/vera_pcm.c",
        # pcm.v:110-169
        "find": "fs.late[fs.late_n++] = (int8_t)((int)clocks - 512);",
        "into": "(void)0;",
        "count": 1,
        "caught_by": ["vera_pcm", "vera_accuracy"],
    },
    {
        "name": "PCM fetch starts on the render, not 2 clocks before",
        "file": "src/vera_pcm.c",
        # pcm.v:85-131
        "find": "#define FX_START (-2)",
        "into": "#define FX_START (-1)",
        "count": 1,
        "caught_by": ["vera_pcm", "vera_accuracy"],
    },
    {
        "name": "PCM flag reads run the fetch to its end",
        "file": "src/vera_pcm.c",
        # top.v:227, timed on the 49.0.6 netlist
        "find": "fetch_run(&f, read_until(clocks));\n\tuint8_t result = ctrl;",
        "into": "fetch_run(&f, FX_END);\n\tuint8_t result = ctrl;",
        "count": 1,
        "caught_by": ["vera_pcm", "vera_accuracy"],
    },
    {
        "name": "PCM flag reads see the FIFO when a write would land",
        "file": "src/vera_pcm.c",
        # top.v:227, timed on the 49.0.6 netlist
        "find": "return clocks == 0 || late(clocks) ? FX_END : (int)clocks - PCM_READ_EARLY;",
        "into": "return clocks == 0 || late(clocks) ? FX_END : (int)clocks;",
        "count": 1,
        "caught_by": ["vera_pcm", "vera_accuracy"],
    },
    {
        "name": "PCM state saves the fetch as finished",
        "file": "src/vera_pcm.c",
        # vera_pcm.c pcm_state_save
        "find": "ss_put_u8(w, (uint8_t)fs.x);",
        "into": "ss_put_u8(w, (uint8_t)FX_END);",
        "count": 1,
        "caught_by": ["pcm_state"],
    },
    {
        "name": "PCM volume truncates toward zero",
        "file": "src/vera_pcm.c",
        # pcm.v:221 takes bits 21:6 of the product: a floor.
        "find": "*(buf++) = (int16_t)(((int32_t)fs.cur_l * volume_lut[ctrl & 0xF]) >> 6);",
        "into": "*(buf++) = (int16_t)(((int32_t)fs.cur_l * volume_lut[ctrl & 0xF]) / 64);",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "PCM output survives a FIFO reset",
        "file": "src/vera_pcm.c",
        # pcm.v:104-108 zeroes the output while the FIFO is empty.
        "find": "zero at once.\n\tif (fs.x >= FX_END && fs.cnt == 0) {",
        "into": "zero at once.\n\tif (0) {",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "PCM holds its output after a partial sample",
        "file": "src/vera_pcm.c",
        # pcm.v:104-108: bytes taken short of a sample leave the output at zero.
        "find": "forces the output to zero.\n\t\t\tif (empty) {",
        "into": "forces the output to zero.\n\t\t\tif (0) {",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA ISR clears on a written zero",
        "file": "src/video.c",
        # top.v:441-443 clear a latch when the written bit is one:
        #   irq_status_vsync_next = irq_status_vsync_r & !write_data[0];
        # Inverting that acknowledges every pending source whenever a program clears one.
        "find": "isr &= ~(value & 0x07);",
        "into": "isr &= ~(~value & 0x07);",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA IEN stores a fifth enable bit",
        "file": "src/video.c",
        # top.v:178 reads bits 5:4 as 2'b0 and top.v:434-437 give them no write
        # target, so a program cannot store anything there.
        "find": "ien = value & 0xF;",
        "into": "ien = value & 0x1F;",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA IRQLINE bit 8 comes from the wrong IEN bit",
        "file": "src/video.c",
        # top.v:433  irq_line_next[8] = write_data[7];
        # The compare value is split across $9F26 and $9F28; taking the high
        # bit from bit 6 puts it where the scanline readback is instead.
        "find": "irq_line = (irq_line & 0xFF) | ((value >> 7) << 8);",
        "into": "irq_line = (irq_line & 0xFF) | (((value >> 6) & 1) << 8);",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA ISR bit 3 latches instead of following the FIFO",
        "file": "src/video.c",
        # top.v:179 takes bit 3 from the audio_fifo_low wire, not a latch, so
        # it reports the FIFO level at the instant of the read.
        "find": "case 0x07: return isr | (pcm_is_fifo_almost_empty_at(audio_vera_read_clocks()) ? 8 : 0);",
        "into": "case 0x07: return isr;",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA asserts IRQ regardless of the enables",
        "file": "src/video.c",
        # top.v:1201  assign extbus_irq_n = (irq_status & irq_enable) == 0;
        # Dropping the mask interrupts on every VSYNC.
        "find": "if (isr & ien) {",
        "into": "if (isr) {",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA IEN bit 6 reports a stored bit, not the scanline",
        "file": "src/video.c",
        # top.v:178 sources bit 6 from scanline[8], live, with nothing writing it.
        "find": "((scanline & 0x100) >> 2)",
        "into": "0",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA collision nibble accumulates across frames",
        "file": "src/video.c",
        # sprite_renderer.v:402  frame_collision_mask_next = cur_collision_mask_r;
        # Assigned unconditionally at frame_done, so the nibble describes the
        # frame just ended. ORing instead makes a collision permanent.
        "find": "isr = (isr & 0xf) | sprite_line_collisions;",
        "into": "isr = isr | sprite_line_collisions;",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA sprite collision mask is read from the wrong nibble",
        "file": "src/video.c",
        # sprite_renderer.v:82  wire [3:0] sprite_attr_collision_mask = sprite_attr[23:20];
        # The top half of attribute byte 6; the bottom half is z-depth and the
        # flip bits.
        "find": "props->sprite_collision_mask = sprite_data[sprite][6] & 0xf0;",
        "into": "props->sprite_collision_mask = (sprite_data[sprite][6] & 0x0f) << 4;",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA sprites collide where their masks differ",
        "file": "src/video.c",
        # sprite_renderer.v:328 uses the mask directly:
        #   ... ? (linebuf_rddata[15:12] & sprite_collision_mask_r) : 4'b0;
        "find": "sprite_line_collisions |= sprite_line_mask[line_x] & props->sprite_collision_mask;",
        "into": "sprite_line_collisions |= sprite_line_mask[line_x] & ~props->sprite_collision_mask;",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA SCANLINE reads the beam line",
        "file": "src/video.c",
        # composer.v:126-127: SCANLINE is the composer's counter, a line ahead.
        "find": "return prev >= 512 ? 511 : comp_line_counter(y) & 0x1FF;",
        "into": "return prev >= 512 ? 511 : y & 0x1FF;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA line IRQ status sets on the line's first clock",
        "file": "src/video.c",
        # top.v:451-452: line_irq is registered before the status latch.
        "find": "if (line_irq_pending && vga_scan_pos_x >= 2) {",
        "into": "if (line_irq_pending) {",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA hidden sprite pixel writes its collision mask",
        "file": "src/video.c",
        # sprite_renderer.v:319: the mask goes in with the pixel, if it is drawn.
        "find": "sprite_line_collisions |= sprite_line_mask[line_x] & props->sprite_collision_mask;",
        "into": "sprite_line_collisions |= sprite_line_mask[line_x] & props->sprite_collision_mask;"
                " sprite_line_mask[line_x] |= props->sprite_collision_mask;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA sprite fetch ignores layer requests",
        "file": "src/video.c",
        # vram_if.v:124-138: sprites are granted VRAM last.
        "find": "while (rt < SPRITE_RENDER_TIME && (taken[rt] || port_bus[rt])) {",
        "into": "while (rt < SPRITE_RENDER_TIME && ((taken[rt] && rt < 1) || port_bus[rt])) {",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA sprite fetch ack is combinational",
        "file": "src/video.c",
        # vram_if.v:142-146: the ack is registered.
        "find": "\t\t\t\trt += 2;\n",
        "into": "\t\t\t\trt += 1;\n",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA sprite pixel on the last render clock is drawn",
        "file": "src/video.c",
        "find": "const bool last = rt == SPRITE_RENDER_TIME;",
        "into": "const bool last = rt == SPRITE_RENDER_TIME + 1;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA sprite pixel on the last render clock is dropped",
        "file": "src/video.c",
        # top.v:731-739: it is written into the buffer rendered next.
        "find": "sprite_carry = (sprite_carry_t){ 1,",
        "into": "sprite_carry = (sprite_carry_t){ 0,",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA sprites drawn only on lines 0-479",
        "file": "src/video.c",
        # composer.v:147-162: render_start follows the window, not the display.
        "find": "\tif (sprite_start) {\n",
        "into": "\tif (sprite_start && y < SCREEN_HEIGHT) {\n",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA palette write lands a pixel early",
        "file": "src/video.c",
        "find": "scan_out_to(write_dot());",
        "into": "scan_out_to(write_dot() - 1);",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA layer 1 wins VRAM arbitration",
        "file": "src/video.c",
        # vram_if.v:133-158: interface 1 (layer 0) before interface 2 (layer 1).
        "find": "s[1].ack = req1 && !req0 && !cpu;",
        "into": "s[1].ack = req1 && !cpu;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA layer fetch ignores writes made during the line",
        "file": "src/video.c",
        "find": "layers_written |= e->reg <= FL_DC_VIDEO;",
        "into": "layers_written |= false;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA ISR write clears the collision bits",
        "file": "src/video.c",
        "find": "isr &= ~(value & 0x07);",
        "into": "isr &= ~value;",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA reset keeps the pending sprite collisions",
        "file": "src/video.c",
        # sprite_renderer.v:416  cur_collision_mask_r <= 0;
        # The half of the sprite reset that is right. Dropping it carries
        # collisions from before a reset into the frame after it.
        "find": "\tsprite_line_collisions = 0;\n\n\tvga_scan_pos_x = 0;",
        "into": "\tvga_scan_pos_x = 0;",
        "count": 1,
        "caught_by": ["vera_reset"],
    },
    {
        "name": "VERA sprite z-depth is ignored",
        "file": "src/video.c",
        # sprite_renderer.v:81  wire [1:0] sprite_attr_z = sprite_attr[19:18];
        # A z-depth of zero is not drawn, which is how a guest retires a
        # sprite. test_vera_reset.c measures a reset by whether sprites stop,
        # so this breaks the channel the rest of that file reads.
        "find": "props->sprite_zdepth = (sprite_data[sprite][6] >> 2) & 3;",
        "into": "props->sprite_zdepth = 1;",
        "count": 1,
        "caught_by": ["vera_reset"],
    },
    {
        "name": "VERA layer map base is shifted one bit short",
        "file": "src/video.c",
        # layer_renderer.v:107  wire [14:0] map_addr = {map_baseaddr, 7'b0} + map_idx[15:1];
        # The register names a byte address of register x 512. A shift of 8
        # puts the tilemap at half the offset the guest asked for.
        "find": "props->map_base       = reg_layer[layer][1] << 9;",
        "into": "props->map_base       = reg_layer[layer][1] << 8;",
        "count": 1,
        "caught_by": ["vera_layer"],
    },
    {
        "name": "VERA tile base takes in the two size bits",
        "file": "src/video.c",
        # top.v:384-385 forces tile_baseaddr[1:0] to zero on write; bits 1 and 0
        # of the register are the tile height and width. Letting them into the
        # address moves the tile data whenever the tile size changes.
        "find": "props->tile_base      = (reg_layer[layer][2] & 0xFC) << 9;",
        "into": "props->tile_base      = (reg_layer[layer][2] & 0xFF) << 9;",
        "count": 1,
        "caught_by": ["vera_layer"],
    },
    {
        "name": "VERA map width starts at 16 tiles",
        "file": "src/video.c",
        # layer_renderer.v:100 masks the column index to 5 bits at map_width 0,
        # so the narrowest map is 32 tiles. Starting an octave low halves every
        # map and moves the end of the tilemap with it.
        "find": "props->mapw_log2 = 5 + ((reg_layer[layer][0] >> 4) & 3);",
        "into": "props->mapw_log2 = 4 + ((reg_layer[layer][0] >> 4) & 3);",
        "count": 1,
        "caught_by": ["vera_layer"],
    },
    {
        "name": "VERA layer 1 registers are written to layer 0",
        "file": "src/video.c",
        # top.v:222-228 gives layer 1 its own registers at 5'h14-5'h1A. One
        # bank behind both sets of addresses would leave the two layers sharing
        # a configuration.
        "find": "reg_layer[1][reg - 0x14] = (reg == 0x18 || reg == 0x1A) ? (value & 0x0f) : value;",
        "into": "reg_layer[0][reg - 0x14] = (reg == 0x18 || reg == 0x1A) ? (value & 0x0f) : value;",
        "count": 1,
        "caught_by": ["vera_layer"],
    },
    {
        "name": "VERA layer 0 scroll high bytes keep bits 7:4",
        "file": "src/video.c",
        "find": "reg_layer[0][reg - 0x0D] = (reg == 0x11 || reg == 0x13) ? (value & 0x0f) : value;",
        "into": "reg_layer[0][reg - 0x0D] = value;",
        "count": 1,
        "caught_by": ["vera_layer"],
    },
    {
        "name": "VERA layer row does not wrap at the layer height",
        "file": "src/video.c",
        # layer_renderer.v:86-89 masks the tile row to the map height. Without
        # the mask a tall scroll walks off the end of the tilemap instead of
        # coming back round to the top.
        "find": "return (y + props->vscroll) & (props->layerh_max);",
        "into": "return y + props->vscroll;",
        "count": 1,
        "caught_by": ["vera_layer_rows"],
    },
    {
        "name": "VERA map height starts at 16 tiles",
        "file": "src/video.c",
        # layer_renderer.v:86 masks to 5 bits at map_height 0, so the shortest
        # map is 32 tiles. An octave low halves the wrap point.
        "find": "props->maph_log2 = 5 + ((reg_layer[layer][0] >> 6) & 3);",
        "into": "props->maph_log2 = 4 + ((reg_layer[layer][0] >> 6) & 3);",
        "count": 1,
        "caught_by": ["vera_layer_rows"],
    },
    {
        "name": "VERA tile height is read from the tile width bit",
        "file": "src/video.c",
        # top.v:387-388 takes height from write_data[1] and width from
        # write_data[0]. Swapping them changes which bits of the scrolled line
        # index select the row, per layer_renderer.v:82.
        "find": "props->tileh_log2 = 3 + ((reg_layer[layer][2] >> 1) & 1);",
        "into": "props->tileh_log2 = 3 + (reg_layer[layer][2] & 1);",
        "count": 1,
        "caught_by": ["vera_layer_rows"],
    },
    {
        "name": "VERA default palette entry is wrong",
        "file": "src/video.c",
        # palette_ram.mem is the bitstream's default palette; compared against the file.
        "find": "0x08f,0xbbb,",
        "into": "0x08f,0xbbc,",
        "count": 1,
        "caught_by": ["vera_palette"],
    },
    {
        "name": "VERA steps the whole instruction after catching up",
        "file": "src/video.c",
        "find": "const unsigned rest = clocks > step_consumed ? clocks - step_consumed : 0;",
        "into": "const unsigned rest = clocks;",
        "count": 1,
        "caught_by": ["vera_catch_up"],
    },
    {
        "name": "VERA drops a frame ended by a catch-up",
        "file": "src/video.c",
        "find": "const bool new_frame = video_step(mhz, (float)rest, false) | step_consumed_frame;",
        "into": "const bool new_frame = video_step(mhz, (float)rest, false);",
        "count": 1,
        "caught_by": ["vera_catch_up"],
    },
    {
        "name": "VERA keeps caught-up cycles across a reset",
        "file": "src/video.c",
        "find": "\tmemset(line_state_valid, 0, sizeof(line_state_valid));\n\tstep_consumed = 0;\n\tstep_consumed_frame = false;\n\tirq_pen = false;",
        "into": "\tmemset(line_state_valid, 0, sizeof(line_state_valid));\n\tirq_pen = false;",
        "count": 1,
        "caught_by": ["vera_catch_up"],
    },
    {
        "name": "VERA sprite fetches ignore the CPU's clocks",
        "file": "src/video.c",
        # vram_if.v:124-138
        "find": "while (rt < SPRITE_RENDER_TIME && (taken[rt] || port_bus[rt])) {",
        "into": "while (rt < SPRITE_RENDER_TIME && taken[rt]) {",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA layer 0 is granted over the CPU",
        "file": "src/video.c",
        # vram_if.v:124-138
        "find": "s[0].ack = req0 && !cpu;",
        "into": "s[0].ack = req0;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA layer 1 is granted over the CPU",
        "file": "src/video.c",
        # vram_if.v:124-138
        "find": "s[1].ack = req1 && !req0 && !cpu;",
        "into": "s[1].ack = req1 && !req0;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA port clocks land a clock late",
        "file": "src/video.c",
        # timed on the 49.0.6 netlist
        "find": "#define PORT_BUS_LEAD (-2)",
        "into": "#define PORT_BUS_LEAD (-1)",
        "count": 1,
        "caught_by": ["vera_accuracy", "vera_port_bus"],
    },
    {
        "name": "VERA port clocks land a clock early",
        "file": "src/video.c",
        # timed on the 49.0.6 netlist
        "find": "#define PORT_BUS_LEAD (-2)",
        "into": "#define PORT_BUS_LEAD (-3)",
        "count": 1,
        "caught_by": ["vera_accuracy", "vera_port_bus"],
    },
    {
        "name": "VERA data port writes skip the fetch-ahead",
        "file": "src/video.c",
        # addr_data.v:947-965
        "find": "note_port_bus(0, reg == 4 && fx_addr1_mode == 3 ? 3 : 2);",
        "into": "note_port_bus(0, reg == 4 && fx_addr1_mode == 3 ? 3 : 1);",
        "count": 1,
        "caught_by": ["vera_accuracy", "vera_port_bus"],
    },
    {
        "name": "VERA ADDR_L writes take no clocks",
        "file": "src/video.c",
        # addr_data.v:549-552, 947-965
        "find": "\t\t\tnote_port_bus(1, 1);\n\t\t\tio_rddata[io_addrsel] = video_space_read(io_addr[io_addrsel]);\n\t\t\tbreak;\n\t\tcase 0x01:",
        "into": "\t\t\tio_rddata[io_addrsel] = video_space_read(io_addr[io_addrsel]);\n\t\t\tbreak;\n\t\tcase 0x01:",
        "count": 1,
        "caught_by": ["vera_accuracy", "vera_port_bus"],
    },
    {
        "name": "VERA port clocks carry into the next line",
        "file": "src/video.c",
        # vram_if.v:124-138
        "find": "\tvram_log_n     = 0;\n\tport_bus_clear();\n}",
        "into": "\tvram_log_n     = 0;\n}",
        "count": 1,
        "caught_by": ["vera_accuracy", "vera_port_bus"],
    },
    {
        "name": "VERA layer schedule ignores the CPU's collisions",
        "file": "src/video.c",
        # vram_if.v:124-138
        "find": "layer_bus_base();\n\tif (!layer_bus_cpu_collides()) {\n\t\treturn layer_bus_taken;",
        "into": "layer_bus_base();\n\tif (true) {\n\t\treturn layer_bus_taken;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA layer lateness ignores the CPU's clocks",
        "file": "src/video.c",
        # vram_if.v:124-138
        "find": "return layer_bus_settle + 2 * n >= VGA_SCAN_WIDTH - 1;",
        "into": "return layer_bus_settle >= VGA_SCAN_WIDTH - 1;",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA layers render untimed under port accesses",
        "file": "src/video.c",
        # vram_if.v:124-138
        "find": "(layers_written || layer_bus_late() || vram_log_matters(dc_video) || layer_fsm_unfinished(&layer_fsm[0]) ||",
        "into": "(layers_written || (false && layer_bus_late()) || vram_log_matters(dc_video) || layer_fsm_unfinished(&layer_fsm[0]) ||",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA debugger port accesses take clocks",
        "file": "src/video.c",
        # addr_data.v:658-690
        "find": "\tif (debug_port_write) {\n\t\treturn;\n\t}\n\tfor (int c = write_dot()",
        "into": "\tfor (int c = write_dot()",
        "count": 1,
        "caught_by": ["vera_port_bus"],
    },
    {
        "name": "VERA 2-bit pokes fetch ahead",
        "file": "src/video.c",
        # addr_data.v:886-891
        "find": "note_port_bus(0, 1);\n\t\t\t\tuint8_t mask",
        "into": "note_port_bus(0, 2);\n\t\t\t\tuint8_t mask",
        "count": 1,
        "caught_by": ["vera_port_bus"],
    },
    {
        "name": "VERA layers late on their own render untimed",
        "file": "src/video.c",
        # vram_if.v:124-138
        "find": "layer_bus_settle >= VGA_SCAN_WIDTH - 1 || layer_stale",
        "into": "layer_stale",
        "count": 1,
        "caught_by": ["vera_accuracy", "vera_port_bus"],
    },
    {
        "name": "VERA layers ignore mid-line VRAM writes",
        "file": "src/video.c",
        # vram_if.v:124-146
        "find": "layer_bus_late() || vram_log_matters(dc_video) ||",
        "into": "layer_bus_late() || (false && vram_log_matters(dc_video)) ||",
        "count": 1,
        "caught_by": ["vera_accuracy"],
    },
    {
        "name": "VERA mid-line VRAM writes land a clock early",
        "file": "src/video.c",
        # vram_if.v:124-146; the CPU holds the bus on that clock, so no picture shows it
        "find": "vram_log[k].dot >= c)",
        "into": "vram_log[k].dot > c)",
        "count": 1,
        "caught_by": ["vera_port_bus"],
    },
    {
        "name": "VERA debugger writes are logged as the CPU's",
        "file": "src/video.c",
        # addr_data.v:658-690
        "find": "debug_port_write || vram_log_n == VRAM_LOG_MAX",
        "into": "vram_log_n == VRAM_LOG_MAX",
        "count": 1,
        "caught_by": ["vera_port_bus"],
    },
    {
        "name": "VERA port clocks before render_start are dropped",
        "file": "src/video.c",
        # vram_if.v:124-138
        "find": "\t\tif (c < VGA_SCAN_WIDTH) {\n\t\t\tport_bus[c]",
        "into": "\t\tif (c >= 0 && c < VGA_SCAN_WIDTH) {\n\t\t\tport_bus[c]",
        "count": 1,
        "caught_by": ["vera_port_bus"],
    },
    {
        "name": "VERA clock drift runs backwards",
        "file": "src/video.c",
        # hwtest HW0C
        "find": "return width * clock_drift_ppm * 1e-6f;",
        "into": "return -width * clock_drift_ppm * 1e-6f;",
        "count": 1,
        "caught_by": ["vera_port_bus"],
    },
    {
        "name": "VERA SCANLINE never reads torn",
        "file": "src/video.c",
        # top.v:180, 240; hwtest HW0B
        "find": "late |= 1 << b;",
        "into": "late |= 0;",
        "count": 1,
        "caught_by": ["vera_port_bus"],
    },
    {
        "name": "VERA SCANLINE bits rise as late as they fall",
        "file": "src/video.c",
        # top.v:180, 240; hwtest HW0B
        "find": "if (ns < ((now >> b) & 1 ? rise_ns[b] : fall_ns[b])) {",
        "into": "if (ns < (true ? fall_ns[b] : rise_ns[b])) {",
        "count": 1,
        "caught_by": ["vera_port_bus"],
    },
    {
        "name": "VERA SCANLINE tears for the debugger",
        "file": "src/video.c",
        # top.v:180, 240; hwtest HW0B
        "find": "return debugOn || ntsc_mode ? scanline & 0xFF : scanline_on_bus();",
        "into": "return ntsc_mode ? scanline & 0xFF : scanline_on_bus();",
        "count": 1,
        "caught_by": ["vera_port_bus"],
    },
    {
        "name": "VERA's IRQ line is sampled at the step's end",
        "file": "src/video.c",
        # hwtest HW5 records $80 and $81.
        "find": "\t\tvideo_catch_up(clocks - 2);\n\t\tline = video_get_irq_out() || clocks - 2 < irq_hold;",
        "into": "\t\tvideo_catch_up(clocks);\n\t\tline = video_get_irq_out() || clocks - 2 < irq_hold;",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA releases the IRQ line as the write lands",
        "file": "src/video.c",
        # hwtest HW13 record $DB.
        "find": "|| clocks - 2 < irq_hold;",
        "into": ";",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA releases the IRQ line a cycle early",
        "file": "src/video.c",
        # hwtest HW13 record $DB.
        "find": "#define IRQ_RELEASE_CYCLES 3",
        "into": "#define IRQ_RELEASE_CYCLES 2",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "VERA releases the IRQ line a cycle late",
        "file": "src/video.c",
        # hwtest HW13 record $DB.
        "find": "#define IRQ_RELEASE_CYCLES 3",
        "into": "#define IRQ_RELEASE_CYCLES 4",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
    {
        "name": "a debugger's write holds the IRQ line",
        "file": "src/video.c",
        # x16/writeMemory
        "find": "was_out && !debug_port_write && ",
        "into": "was_out && ",
        "count": 1,
        "caught_by": ["vera_irq"],
    },
]
