// Link seam for testing the real video.c.
//
// The SDL host half of video.c, inert: a test reaching one has left emulation.
//
// video_reset() is called and is deterministic; video_init/update/end are not.
//
// The audio modules are linked for real: video.c routes $9F3B-$9F3D into them.

#include "video_fixture.h"

#include "cpu/registers.h"
#include "glue.h"
#include "render_backend.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ─── Machine state video.c reads ────────────────────────────────────────────

struct regs regs;

uint8_t  activity_led;
uint8_t  MHZ = 8;
uint16_t opcode_addr;
bool     warp_mode;
bool     hidden_windows;
bool     testbench;
bool     enable_midline;
float    clock_drift_ppm;
bool     grab_mouse;
bool     is_gen2;
bool     debugger_enabled;
bool     imgui_debugger_enabled;
bool     disable_emu_cmd_keys;
bool     log_video;
// An enum, not a bool: declaring it too narrow leaves the linker with a symbol
// smaller than the reads against it (MSVC C4739).
gif_recorder_state_t record_gif = RECORD_GIF_PAUSE;
char    *gif_path;
char     window_title[64] = "x16 test";
int      showDebugOnRender;

// ─── Host side: window, input, lifecycle ────────────────────────────────────

void machine_dump(const char *reason) { (void)reason; }
void machine_nmi(void) { }
void machine_paste(char *text, bool handle_free) { (void)text; (void)handle_free; }
void machine_reset(void) { }
void machine_toggle_warp(void) { }
void main_shutdown(void) { }
// The window title (timing.c) and the save-state slot keys (state_slots.c).
void timing_refresh_title(void) { }
// x16/step's sound events (audio_events.c): never on here.
bool audio_events_on = false;
void audio_events_pcm_start(void) { }
const char *(*timing_title_status)(void) = NULL;
bool state_slots_hotkey(SDL_Keycode sym) { (void)sym; return false; }

void handle_keyboard(bool down, SDL_Keycode sym, SDL_Scancode scancode)
	{ (void)down; (void)sym; (void)scancode; }

void joystick_add(int index) { (void)index; }
void joystick_remove(int index) { (void)index; }
void joystick_button_down(int instance_id, uint8_t button) { (void)instance_id; (void)button; }
void joystick_button_up(int instance_id, uint8_t button) { (void)instance_id; (void)button; }

void mouse_button_down(int num) { (void)num; }
void mouse_button_up(int num) { (void)num; }
void mouse_move(int x, int y) { (void)x; (void)y; }
void mouse_send_state(void) { }
void mouse_set_wheel(int8_t y) { (void)y; }

void sdcard_attach(void) { }
void sdcard_detach(void) { }

// vera_spi.c drives the card through these; there is no card in a test.
bool    sdcard_attached;
void    sdcard_select(bool select) { (void)select; }
uint8_t sdcard_handle(uint8_t inbyte) { (void)inbyte; return 0xFF; }

SDL_Surface *CommanderX16Icon(void) { return NULL; }

// video.c declares these itself under _WIN32 and calls them from window setup.
#ifdef _WIN32
void video_win32_set_rounded_corners(SDL_Window *window) { (void)window; }
void video_win32_install_move_hook(SDL_Window *window) { (void)window; }
void video_win32_remove_move_hook(SDL_Window *window) { (void)window; }
#endif

// ─── Debugger overlay ───────────────────────────────────────────────────────

void DEBUGBreakToDebugger(void) { }
bool DEBUGBreakOnStp(uint16_t address, uint8_t bank, bool attached)
{
	(void)address;
	(void)bank;
	return attached;
}
void DEBUGPause(void) { }
bool DEBUGIsRunning(void) { return true; }
void DEBUGFreeUI(void) { }
void DEBUGInitUI(render_backend_t *r) { (void)r; }
void DEBUGRenderDisplay(int width, int height) { (void)width; (void)height; }
void DEBUGSetStopReason(const char *reason) { (void)reason; }

// ─── Audio mixing ───────────────────────────────────────────────────────────
//
// video.c calls this before each audio register access; only the pull is stubbed.

void audio_render(void) { }

// VERA clocks since the last audio render, which a test sets; 0 when audio
// does not run.
unsigned video_fixture_vera_clocks;
unsigned audio_vera_clocks(void) { return video_fixture_vera_clocks; }
unsigned audio_vera_read_clocks(void) { return video_fixture_vera_clocks; }
