// Commander X16 Emulator
// Copyright (c) 2019 Michael Steil
// All rights reserved. License: 2-clause BSD

#ifndef _VIDEO_H_
#define _VIDEO_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <SDL.h>
#include "glue.h"
#include "screen_text.h"

#ifdef __cplusplus
extern "C" {
#endif

bool video_init(int window_scale, float screen_x_scale, const char *quality,
                const char *render_driver, bool fullscreen, float opacity);
void video_reset(void);
// Fill VRAM from a fixed seed at every reset rather than from rand().
void video_set_random_seed(uint32_t seed);
// Drop the host's keyboard, mouse and controller events (quit still works).
void video_set_ignore_host_input(bool on);
bool video_step(float mhz, float steps, bool midline);
// Step VERA up to the access OFFSET cycles into the current instruction.
void video_catch_up(unsigned offset);
// After the instruction: step the CLOCKS cycles it took, less any already
// caught up. True if a frame ended during the instruction.
bool video_step_rest(float mhz, unsigned clocks);
bool video_irq_line(unsigned clocks);
bool video_update(void);
void video_present_no_input(void);
void video_repaint_only(void);
void video_thumbnail(uint32_t *out, int w, int h);
// The ImGui debugger window, in builds configured with -DENABLE_IMGUI.
// Both are always defined: without the UI, available() is false and the pump
// reports "stay paused", so call sites need no #ifdef.
bool video_debug_ui_available(void);
int  video_debug_ui_pump_paused(void);
bool video_is_debug_ui_window(Uint32 window_id);
bool video_event_targets_debug_ui(const SDL_Event *ev);
void video_debug_ui_shortcut_key(const SDL_Event *ev);
void video_debug_ui_feed_event(const SDL_Event *ev);

// ─── The host key (hostkey.h) ──────────────────────────────────────────────
// Every key event from either window goes through video_host_key_event()
// first, running or paused; true means it was the host key's and must go no
// further. The emulator's own commands -- reset, paste, fullscreen, save
// states and the rest -- are the host key plus a key, so none of the guest's
// keys or Ctrl combinations is taken. -ctrlkeys brings back upstream's Ctrl
// (Cmd on macOS) shortcuts as well.
bool        video_host_key_event(const SDL_Event *ev);
// A key by SDL's name ("ScrollLock", "Right Ctrl", "F13") or "Scroll Lock",
// "Right Cmd", "Right Win", "Menu". The command line's choice beats the
// debugger's saved one. False for a name that is not a key.
bool        video_set_host_key(const char *name, bool from_cli);
void        video_set_ctrl_shortcuts(bool on, bool from_cli);
const char *video_host_key_name(void);

// ─── Window placement ──────────────────────────────────────────────────────
// The debugger saves where both windows were in imgui.ini and puts them back
// at the next start. x/y/w/h are the window's *normal* (un-maximized) rect in
// SDL screen coordinates; `maximized` says whether it was maximized on top of
// that, so restoring down afterwards still lands on the remembered rect.
typedef enum {
	VIDEO_WINDOW_MAIN,
	VIDEO_WINDOW_DEBUGGER,
	VIDEO_WINDOW_COUNT
} video_window_t;

typedef struct {
	int  x, y, w, h;
	bool maximized;
} video_window_geometry_t;

// The last normal rect seen for the window. False when that window does not
// exist or has never been seen in its normal state.
bool video_window_geometry(video_window_t which, video_window_geometry_t *out);
// Move and size a window to a saved placement. Ignored when nothing of its
// title bar would land on a connected display (a monitor since unplugged),
// for the main window in fullscreen, and for hidden (benchmark) windows.
void video_restore_window_geometry(video_window_t which, const video_window_geometry_t *g);
// Look at both windows; true when either moved, resized or changed maximized
// state since the last call. Cheap enough to call once per debugger frame.
bool video_window_geometry_poll(void);

// ─── Debug view accessors ──────────────────────────────────────────────────
// Per-scanline history of the layer registers each display line was actually
// rendered with. Programs rewrite MAPBASE/TILEBASE/scroll part-way down a frame
// from a line IRQ ("raster split"), so one register snapshot describes only one
// band of the screen.
//
// out_regs receives the 7 layer registers L?_CONFIG..L?_VSCROLL_H; out_eff_y is
// the composer's effective layer Y for that line, before the layer's own
// VSCROLL; out_layer_row is the row of the layer image the line displayed,
// recorded rather than derivable because the renderer mixes two register
// generations; out_enabled is false for a line the layer did not reach the
// screen on, including border lines outside the active display window. Returns
// false if the line is out of range or has not been rendered yet. Every
// out-parameter is optional.
//
// Accurate for the common shape of a raster split -- a program rewriting
// MAPBASE/TILEBASE/scroll from a line IRQ so that horizontal bands differ --
// and approximate in narrower ones. Known limits: out_regs is the layout
// generation, one behind the generation the row was computed from, so a scroll
// change at the split misleads anything derived from out_regs alone; bitmap
// mode takes its palette offset from the live registers, so a palette change at
// a split reports up to two lines late; there is one snapshot per scanline and
// the last render_line() call wins, so a mid-line change is not represented;
// settlement is tracked per line rather than per layer; and a split that
// changes tile geometry falls back to the live registers for those rows.
// Getting these exact means having each render_layer_line_* publish the state
// it actually used, rather than reconstructing it from outside as this does.
bool video_get_layer_line_state(uint8_t layer, uint16_t line, uint8_t out_regs[7],
                                uint16_t *out_eff_y, bool *out_enabled,
                                uint16_t *out_layer_row);
uint16_t video_get_scanline_count(void);

// The frame period video_step() actually raises a new frame on, expressed in
// VERA's 25 MHz dot clock and in scanlines. Together with the CPU clock these
// give the cycles a program has between vsyncs, which is what a performance
// budget is measured against.
//
// NTSC reports a FIELD, not a full interlaced frame, because a field is what
// video_step() signals a new frame at -- and it is also what a program syncing
// to VSYNC actually gets.
uint32_t video_frame_dot_clocks(void);
uint16_t video_frame_scanlines(void);
uint64_t video_screen_hash(void);

// The picture as it stands, as a PNG in memory for the caller to free. NULL if
// it could not be encoded. The picture is drawn a scanline at a time, so it is
// only a whole frame at a frame boundary.
uint8_t *video_screenshot_png(size_t *out_len, int *out_w, int *out_h);

// Everything VERA holds that its registers do not read back, for a debugger.
// Copies; nothing in the machine changes. The FX position and increment fields
// are the emulator's 16.16 fixed point, wider than the hardware's own precision.
struct video_port_state {
	uint32_t address;
	uint8_t  increment_code;    // the five bits in ADDRx_H
	int      increment;         // the step that code selects
	uint8_t  prefetch;          // what the next read of the data port returns
	bool     nibble;
	bool     nibble_increment;
};

struct video_state {
	struct video_port_state port[2];
	uint8_t  addrsel, dcsel;
	uint8_t  ien, isr;
	uint16_t irq_line;
	bool     irq_out;
	bool     ntsc;
	uint16_t scanline;

	uint8_t  fx_addr1_mode;
	bool     fx_4bit_mode, fx_16bit_hop, fx_cache_byte_cycling, fx_cache_fill, fx_cache_write;
	bool     fx_trans_writes, fx_2bit_poly, fx_2bit_poking, fx_cache_increment_mode;
	bool     fx_cache_nibble_index, fx_multiplier, fx_subtract, fx_affine_clip;
	uint8_t  fx_cache_byte_index, fx_16bit_hop_align;
	int32_t  fx_x_increment, fx_y_increment;
	uint32_t fx_x_position, fx_y_position;
	uint16_t fx_poly_fill_length;
	uint32_t fx_affine_tile_base, fx_affine_map_base;
	uint8_t  fx_affine_map_size;
	uint8_t  fx_cache[4];
	int32_t  fx_accumulator;
};

void video_get_state(struct video_state *out);

// How a layer is laid out, for reading its text back. layer is 0 or 1.
void video_get_text_layout(int layer, screen_text_layout_t *out);

// Size in layer pixels of the image the composer is actually displaying: the
// active window (DC_HSTART/HSTOP, DC_VSTART/VSTOP) scaled by DC_HSCALE/VSCALE.
// Viewers use this to size themselves to the current video mode.
void video_get_active_layer_size(int *out_w, int *out_h);

// Cycles until the next enabled VERA interrupt and the ISR bit that will cause
// it (1 = VSYNC, 2 = LINE); false when neither is enabled.
bool video_next_irq(float mhz, uint32_t *out_cycles, uint8_t *out_source);
void video_get_irq_state(uint8_t *out_ien, uint8_t *out_isr, uint16_t *out_irq_line);
void video_end(void);
bool video_get_irq_out(void);
void video_save(SDL_RWops *f);
uint8_t video_read(uint8_t reg, bool debugOn);
void video_write(uint8_t reg, uint8_t value);

// Announce that the next video_write() is the DEBUGGER's, not the guest's, so
// its data-port traffic is not charged to VERA's bandwidth accounting.
// video_read() is told the same thing directly, as its debugOn argument.
void video_set_debug_write(bool on);

// Where in VRAM a data-port write landed: the fixed regions, then each layer's
// map and tile (or bitmap) area as the layer registers stand at the moment of
// the write. Layer 1 is checked first; anything else is OTHER.
typedef enum {
	VIDEO_VRAM_PSG = 0,
	VIDEO_VRAM_PALETTE,
	VIDEO_VRAM_SPRITES,
	VIDEO_VRAM_L0_MAP,
	VIDEO_VRAM_L0_TILES,
	VIDEO_VRAM_L1_MAP,
	VIDEO_VRAM_L1_TILES,
	VIDEO_VRAM_OTHER,
} video_vram_region_t;

// Every non-debug data-port write to VRAM, when set: the address, the byte,
// its region, and whether it was a VERA FX cache write (four bytes from one
// store, `address` the first). NULL (the default) costs a load and a branch
// per data-port write.
typedef void (*video_vram_tap_fn)(uint32_t address, uint8_t value, video_vram_region_t region,
                                  bool fx4);
extern video_vram_tap_fn video_vram_write_tap;

// A guest store has landed in VRAM, through data port `port`. Called once per
// byte that actually changed hands, so a masked or transparent FX write is not
// reported. NULL unless a VRAM watch is armed.
typedef void (*video_vram_watch_fn)(uint32_t address, uint8_t value, int port);
extern video_vram_watch_fn video_vram_watch_hook;
void video_update_title(const char* window_title);

uint8_t via1_read(uint8_t reg, bool debug);
void via1_write(uint8_t reg, uint8_t value);

// For debugging purposes only:
uint8_t video_space_read(uint32_t address);
void video_space_write(uint32_t address, uint8_t value);

// The palette and sprite attributes the renderer uses. These are held apart from
// VRAM at $1FA00 and $1FC00, and differ from it after a reset or an FX cache write.
void video_debug_get_palette(uint8_t out[512]);
void video_debug_get_sprite_attr(int sprite, uint8_t out[8]);

bool video_is_tilemap_address(int addr);
bool video_is_tiledata_address(int addr);
bool video_is_special_address(int addr);

uint32_t video_get_address(uint8_t sel);
uint32_t video_get_fx_accum(void);
uint8_t video_get_dc_value(uint8_t reg);

#ifdef __cplusplus
}
#endif

#endif
