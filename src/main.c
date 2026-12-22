// Commander X16 Emulator
// Copyright (c) 2019,2022 Michael Steil
// All rights reserved. License: 2-clause BSD

// Feature-test macros for glibc-style libcs only. macOS hides BSD extensions
// this code uses when they are set, and MSVC's CRT ignores them entirely.
#if !defined(__APPLE__) && !defined(_MSC_VER)
#define _XOPEN_SOURCE   600
#define _POSIX_C_SOURCE 1
#endif
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "export_paths.h"
#include "compat.h"
#include <limits.h>
#include <math.h>
#ifdef __MINGW32__
#include <ctype.h>
#endif
#include "cpu/fake6502.h"
#include "timing.h"
#include "disasm.h"
#include "files.h"
#include "memory.h"
#include "c_frames.h"
#include "c_frames_host.h"
#include "video.h"
#include "via.h"
#include "serial.h"
#include "i2c.h"
#include "rtc.h"
#include "smc.h"
#include "vera_spi.h"
#include "sdcard.h"
#include "sdcard_fat.h"
#include "ieee.h"
#include "glue.h"
#include "debugger.h"
#include "dbg_info.h"
#include "dbg_load.h"
#include "debug_server.h"
#include "source_view.h"
#include "code_map.h"
#include "perf_budget.h"
#include "perf_hist.h"
#include "host_prof.h"
#include "profile_session.h"
#include "input_script.h"
#include "rom_syms.h"
#include "keyboard.h"
#include "keytype.h"
#include "io_trace.h"
#ifdef HAS_IMGUI
#include "debug_ui/debug_ui.h"
#endif
#include "vera_bandwidth.h"
#include "cpu/irq_ctx.h"
#include "utf8.h"
#include "iso_8859_15.h"
#include "joystick.h"
#include "rom_symbols.h"
#include "ymglue.h"
#include "audio.h"
#include "version.h"
#include "mcp_server.h"
#include "wav_recorder.h"
#include "testbench.h"
#include "cartridge.h"
#include "midi.h"
#include "git_rev.h"
#include "savestate.h"
#include "state_slots.h"
#include "input_log.h"
#include "input_log_host.h"
#include "keyframes_host.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <pthread.h>
#endif

void *emulator_loop(void *param);
void emscripten_main_loop(void);

// This must match the KERNAL's set!
char *keymaps[] = {
	"en-us",
	"en-us-int",
	"en-gb",
	"sv",
	"de",
	"da",
	"it",
	"pl",
	"nb",
	"hu",
	"es",
	"fi",
	"pt-br",
	"cz",
	"jp",
	"fr",
	"de-ch",
	"en-us-dvo",
	"et",
	"fr-be",
	"fr-ca",
	"is",
	"pt",
	"hr",
	"sk",
	"sl",
	"lv",
	"lt",
};

#ifdef PERFSTAT
uint32_t stat[65536];
#endif

bool debugger_enabled = false;
// -imgui: the graphical debugger window. Independent of debugger_enabled, so
// the two UIs can be used together or separately. Always defined, even in a
// build without the UI, so the emulator loop needs no #ifdef.
bool imgui_debugger_enabled = false;
// True when a local interactive debugger was asked for (-debug/-bp/-wp), as
// distinct from the machinery merely being switched on. A DAP client uses this
// to decide whether anyone is left to resume the machine if it disconnects.
bool debug_window_enabled = false;
char *paste_text = NULL;
char *clipboard_buffer = NULL;
char paste_text_data[65536];
bool pasting_bas = false;

// -prg, -bas and -run text is typed on the keyboard: each character becomes key
// events through the SMC, from the KERNAL's active layout, and a line starts
// once the screen editor waits for input. -paste pastes it into KEYD instead.
#define TYPE_GAP_US       16667
#define TYPE_HOLD_US      50000
#define TYPE_LAST_HOLD_US 100000
bool paste_start_text = false;
static const char *typing = NULL;
static keytype_event_t type_ev[KEYTYPE_MAX_EVENTS];
static int type_ev_n, type_ev_i;
static bool type_wait_ready, type_after_cr, type_warned;
static uint32_t type_last_at;
// x16/type's text, which typing points into. Without type_wait_editor, a line
// starts once the keys before it are taken (SMC queue and KEYD empty): a
// running program never blinks the editor's cursor.
static char *type_buf = NULL;
static bool type_wait_editor;

uint16_t num_banks = 1;
uint16_t num_ram_banks = 64; // 512 KB default

bool log_video = false;
bool log_speed = false;
bool log_keyboard = false;
bool dump_cpu = false;
bool dump_ram = true;
bool dump_bank = true;
bool dump_vram = false;
bool warp_mode = false;
bool warp_held = false;

// -bench: run `bench_frames` emulated frames after `bench_warmup` frames of
// warm-up, print where the host's time went, and exit. See host_prof.h.
static uint32_t    bench_frames = 0;
static uint32_t    bench_warmup = 600;
// -profile: after `capture_cli_warmup` frames, capture `capture_cli_frames`
// frames, print the report and exit. See profile_capture.h.
static uint32_t    capture_cli_frames = 0;
static uint32_t    capture_cli_warmup = 600;
static uint32_t    capture_cli_recorders = CAP_REC_HIST | CAP_REC_TREE; // -profilerec
static const char *rom_syms_dir = NULL; // -romsyms; default: rom.bin's folder
static const char *profile_out  = NULL; // -profileout: <prefix>.folded / .json
// -input / -inputscript / -autostart: joypad and keyboard events replayed at
// set frames. See input_script.h.
static bool        input_script_loaded = false;
#ifdef HAS_IMGUI
// Only an ImGui build reads these, so only an ImGui build has them: a build
// without the debugger would otherwise set them and never read them.
static const char *bench_ui_panels = NULL; // -uipanels
static bool        bench_ui_iotrace = false; // -uiiotrace
#endif
static uint32_t    host_prof_last_cycles;
bool warp_pastes = false;
bool grab_mouse = false;
echo_mode_t echo_mode;
bool save_on_exit = true;
bool disable_emu_cmd_keys = false;
bool set_system_time = false;
// -deterministic, -seed, -nohostjoy: see usage().
bool     deterministic_mode = false;
bool     random_seed_set    = false;
uint32_t random_seed        = 0;
bool     no_host_joysticks  = false;
bool has_serial = false;
bool no_ieee_intercept = false;
bool has_via2 = false;
gif_recorder_state_t record_gif = RECORD_GIF_DISABLED;
char *gif_path = NULL;
char *wav_path = NULL;
uint8_t *fsroot_path = NULL;
// hostfs fills fsroot_path in with the working directory when there is no
// -fsroot, so the pointer alone cannot say whether anyone chose a folder.
bool fsroot_given = false;
uint8_t *startin_path = NULL;
uint8_t keymap = 0; // KERNAL's default
static bool keymap_set = false;
int window_scale = 1;
float screen_x_scale = 1.0;
float window_opacity = 1.0;
char *scale_quality = "best";
char *render_driver = NULL;
bool test_init_complete=false;
bool headless = false;
bool hidden_windows = false;
bool fullscreen = false;
bool testbench = false;
bool enable_midline = false;
float clock_drift_ppm = 0;
bool ym2151_irq_support = true;
char *cartridge_path = NULL;

bool has_midi_card = false;
uint16_t midi_card_addr;

bool using_hostfs = true;

// Per-instruction clock reference. File-scope so emulator_step_during_move()
// (run from the Windows modal move/resize loop) advances the peripheral clocks
// in lock-step with emulator_loop() and neither double-counts the other's ticks.

uint8_t MHZ = 8;

#ifdef TRACE
bool trace_mode = false;
uint16_t trace_address = 0;
#endif

int instruction_counter;
SDL_RWops *prg_file;
bool prg_finished_loading;
int prg_override_start = -1;
bool run_after_load = false;

char *nvram_path = NULL;

bool pwr_long_press=false;
bool is_gen2 = false;

#ifdef TRACE
#include "rom_labels.h"
#include "rom_lst.h"
char *
label_for_address(uint16_t address)
{
	uint16_t *addresses;
	char **labels;
	int count;
	switch (memory_get_rom_bank()) {
		case 0:
			addresses = addresses_bank0;
			labels = labels_bank0;
			count = sizeof(addresses_bank0) / sizeof(uint16_t);
			break;
		case 1:
			addresses = addresses_bank1;
			labels = labels_bank1;
			count = sizeof(addresses_bank1) / sizeof(uint16_t);
			break;
		case 2:
			addresses = addresses_bank2;
			labels = labels_bank2;
			count = sizeof(addresses_bank2) / sizeof(uint16_t);
			break;
		case 3:
			addresses = addresses_bank3;
			labels = labels_bank3;
			count = sizeof(addresses_bank3) / sizeof(uint16_t);
			break;
		case 4:
			addresses = addresses_bank4;
			labels = labels_bank4;
			count = sizeof(addresses_bank4) / sizeof(uint16_t);
			break;
		case 5:
			addresses = addresses_bank5;
			labels = labels_bank5;
			count = sizeof(addresses_bank5) / sizeof(uint16_t);
			break;
		case 6:
			addresses = addresses_bank6;
			labels = labels_bank6;
			count = sizeof(addresses_bank6) / sizeof(uint16_t);
			break;
		case 10:
			addresses = addresses_bankA;
			labels = labels_bankA;
			count = sizeof(addresses_bankA) / sizeof(uint16_t);
			break;
		case 11:
			addresses = addresses_bankB;
			labels = labels_bankB;
			count = sizeof(addresses_bankB) / sizeof(uint16_t);
			break;
		case 12:
			addresses = addresses_bankC;
			labels = labels_bankC;
			count = sizeof(addresses_bankC) / sizeof(uint16_t);
			break;
		case 13:
			addresses = addresses_bankD;
			labels = labels_bankD;
			count = sizeof(addresses_bankD) / sizeof(uint16_t);
			break;
		case 14:
			addresses = addresses_bankE;
			labels = labels_bankE;
			count = sizeof(addresses_bankE) / sizeof(uint16_t);
			break;
		case 15:
			addresses = addresses_bankF;
			labels = labels_bankF;
			count = sizeof(addresses_bankF) / sizeof(uint16_t);
			break;
		default:
			addresses = NULL;
			labels = NULL;
	}

	if (!addresses) {
		return NULL;
	}

	for (int i = 0; i < count; i++) {
		if (address == addresses[i]) {
			return labels[i];
		}
	}
	return NULL;
}

char *
lst_for_address(uint16_t address)
{
	if (address < 0xc000) {
		return NULL;
	}

	char **lst;
	switch (memory_get_rom_bank()) {
		case 0: lst = lst_bank0; break;
		case 2: lst = lst_bank2; break;
		case 3: lst = lst_bank3; break;
		case 4: lst = lst_bank4; break;
		case 5: lst = lst_bank5; break;
		case 7: lst = lst_bank7; break;
		case 8: lst = lst_bank8; break;
		case 9: lst = lst_bank9; break;
		case 10: lst = lst_bankA; break;
		case 11: lst = lst_bankB; break;
		case 12: lst = lst_bankC; break;
		case 13: lst = lst_bankD; break;
		case 14: lst = lst_bankE; break;
		case 15: lst = lst_bankF; break;
		default:
			return NULL;
	}
	return lst[address - 0xc000];
}
#endif

void
machine_dump(const char* reason)
{
	printf("Dumping system memory. Reason: %s\n", reason);
	int index = 0;
	char name[32], filename[PATH_MAX];
	for (;;) {
		if (!index) {
			strcpy(name, "dump.bin");
		} else {
			snprintf(name, sizeof name, "dump-%i.bin", index);
		}
		// In the dump folder (Settings), made if it is missing.
		export_path(EXPORT_DUMP, name, filename, sizeof filename);
		if (access(filename, F_OK) == -1) {
			break;
		}
		index++;
	}
	SDL_RWops *f = SDL_RWFromFile(filename, "wb");
	if (!f) {
		printf("Cannot write to %s!\n", filename);
		return;
	}

	if (dump_cpu) {
		SDL_RWwrite(f, &regs.a, sizeof(uint8_t), 1);
		SDL_RWwrite(f, &regs.xl, sizeof(uint8_t), 1);
		SDL_RWwrite(f, &regs.yl, sizeof(uint8_t), 1);
		SDL_RWwrite(f, &regs.sp, sizeof(uint8_t), 1);
		SDL_RWwrite(f, &regs.status, sizeof(uint8_t), 1);
		SDL_RWwrite(f, &regs.pc, sizeof(uint16_t), 1);
	}
	memory_save(f, dump_ram, dump_bank);

	if (dump_vram) {
		video_save(f);
	}

	SDL_RWclose(f);
	printf("Dumped system to %s.\n", filename);
}

void mouse_state_init(void)
{
	kernal_mouse_enabled = 0;
	SDL_ShowCursor((mouse_grabbed || kernal_mouse_enabled) ? SDL_DISABLE : SDL_ENABLE);
}

void
machine_reset()
{
	i2c_reset_state();
	ieee_init();
	memory_reset();
	vera_spi_init();
	via1_init();
	if (has_via2) {
		via2_init();
	}
	video_reset();
	mouse_state_init();
	reset6502(regs.is65c816);
	midi_serial_init();
	code_map_reset();  // discard stale disassembly anchors so post-reset code re-aligns
	dbg_load_reset();  // and any load that was mid-flight
	c_frames_clear();  // the calls it recorded are gone
}

void
machine_nmi()
{
	input_log_end("triggered NMI");
	nmi6502();
}

// One pasted character into the KERNAL's keyboard queue.
void
machine_paste_feed(uint8_t c)
{
	BRAM[KEYD - 0xa000 + BRAM[NDX - 0xa000]] = c;
	BRAM[NDX - 0xa000]++;
}

void
machine_paste(char *s, bool handle_free)
{
	if (s) {
		paste_text = s;
		if (handle_free) {
			clipboard_buffer = s; // so that we can free this later
		}
		pasting_bas = true;
		if (warp_pastes) machine_set_warp(true);
	}
}

// Every warp change re-bases the clock. Leaving warp with a surplus already
// accrued makes the throttle sleep it off, which at a slow target is seconds of
// frozen machine; entering warp with a deficit makes it sprint. The paste paths
// used to set the flag directly and did both.
void
machine_set_warp(bool on)
{
	if (warp_mode == on) {
		return;
	}
	warp_mode = on;
	timing_init();
}

void
machine_toggle_warp()
{
	machine_set_warp(!warp_mode);
	if (warp_held)
		warp_held = warp_mode; // turning it off by hand ends a client's hold
}


static bool
is_kernal()
{
	// only for KERNAL
	return (debug_read6502(0xfff6, 0, USE_CURRENT_X16_BANK) == 'M' &&
			debug_read6502(0xfff7, 0, USE_CURRENT_X16_BANK) == 'I' &&
			debug_read6502(0xfff8, 0, USE_CURRENT_X16_BANK) == 'S' &&
			debug_read6502(0xfff9, 0, USE_CURRENT_X16_BANK) == 'T')
		|| (debug_read6502(0xc008, 0, USE_CURRENT_X16_BANK) == 'M' &&
			debug_read6502(0xc009, 0, USE_CURRENT_X16_BANK) == 'I' &&
			debug_read6502(0xc00a, 0, USE_CURRENT_X16_BANK) == 'S' &&
			debug_read6502(0xc00b, 0, USE_CURRENT_X16_BANK) == 'T');
}

// A breakpoint or watch address as written on the command line: a plain
// address, or a banked one as bb:aaaa. The bare bbaaaa form upstream accepted
// for -debug still works.
//
// An address written on its own carries no bank, so it applies to whichever
// bank is mapped -- writing "A000" says nothing about banks, and should not
// silently mean bank 0. Write "05:A000" to mean one particular bank.
// Returns false (and complains) rather than silently arming address 0 for
// input that is not a valid address, which is what a bare strtol() would do
// with a typo.
static bool
parse_breakpoint_arg(const char *arg, struct breakpoint *out)
{
	char         *end = NULL;
	unsigned long first = strtoul(arg, &end, 16);

	if (end == arg) {
		fprintf(stderr, "Not a hex address: %s\n", arg);
		return false;
	}

	if (*end == ':') {
		const char   *addr_str = end + 1;
		char         *end2     = NULL;
		unsigned long addr     = strtoul(addr_str, &end2, 16);
		if (end2 == addr_str || *end2 != '\0' || addr > 0xFFFF) {
			fprintf(stderr, "Not a valid banked address (expected bb:aaaa): %s\n", arg);
			return false;
		}
		if (first > 0xFF) {
			fprintf(stderr, "Bank out of range (00-FF): %s\n", arg);
			return false;
		}
		if (addr < 0xA000) {
			fprintf(stderr, "$%04lX is not in a banked window, so a bank is meaningless: %s\n",
			        addr, arg);
			return false;
		}
		out->pc      = (int)addr;
		out->bank    = 0;
		out->x16Bank = (int)first;
		return true;
	}

	if (*end != '\0') {
		fprintf(stderr, "Not a hex address: %s\n", arg);
		return false;
	}

	if (first > 0xFFFFFF) {
		fprintf(stderr, "Address out of range: %s\n", arg);
		return false;
	}

	out->bank = 0;
	if (first > 0xFFFF) {
		out->pc      = (int)(first & 0xFFFF);
		out->x16Bank = (int)(first >> 16);
	} else {
		out->pc      = (int)first;
		out->x16Bank = DEBUG_BANK_ANY;   // no bank given: whichever is mapped
	}
	return true;
}

static void
print_render_drivers(void)
{
	printf("Available render drivers:\n");
#ifdef HAS_DX12
	printf("\tdx12 (native)\n");
#endif
	printf("SDL render drivers:\n");
	const int count = SDL_GetNumRenderDrivers();
	for (int i = 0; i < count; i++) {
		SDL_RendererInfo info;
		if (SDL_GetRenderDriverInfo(i, &info) == 0) {
			printf("\t%s\n", info.name);
		}
	}
}

static int
input_key_lookup(const char *name)
{
	const SDL_Scancode sc = SDL_GetScancodeFromName(name);
	return sc == SDL_SCANCODE_UNKNOWN ? -1 : (int)sc;
}

static void
input_add_text(const char *text, const char *source)
{
	char err[160];
	if (!input_script_append(text, input_key_lookup, err, sizeof err)) {
		fprintf(stderr, "%s: %s\n", source, err);
		exit(1);
	}
	input_script_loaded = true;
}

static void
input_add_file(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		fprintf(stderr, "-inputscript: cannot open %s\n", path);
		exit(1);
	}
	fseek(f, 0, SEEK_END);
	const long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	char *text = malloc(len > 0 ? (size_t)len + 1 : 1);
	if (!text) {
		fclose(f);
		fprintf(stderr, "-inputscript: out of memory\n");
		exit(1);
	}
	const size_t got = len > 0 ? fread(text, 1, (size_t)len, f) : 0;
	fclose(f);
	text[got] = 0;
	input_add_text(text, path);
	free(text);
}

// -autostart: tap START on pad 1 -- down 6 frames of every 30 -- for `frames`
// frames, then hand the pad back. A tap rather than a hold: a menu that waits
// for a NEW press (pressed now, up before) never sees a button held from the
// start.
static void
input_add_autostart(uint32_t frames)
{
	if (!frames) {
		return;
	}
	const size_t cap  = ((size_t)frames / 30 + 2) * 64;
	char        *text = malloc(cap);
	if (!text) {
		return;
	}
	size_t at = 0;
	for (uint32_t f = 1; f <= frames; f += 30) {
		at += (size_t)snprintf(text + at, cap - at, "%u joy1 start\n", (unsigned)f);
		if (f + 6 <= frames) {
			at += (size_t)snprintf(text + at, cap - at, "%u joy1 none\n", (unsigned)(f + 6));
		}
	}
	snprintf(text + at, cap - at, "%u joy1 off\n", (unsigned)(frames + 1));
	input_add_text(text, "-autostart");
	free(text);
}

static void
usage()
{
	printf("\nCommander X16 Emulator r%s (%s)", VER, VER_NAME);
#ifdef GIT_REV
	printf(", "GIT_REV);
#endif
	printf("\n(C)2019, 2023 Michael Steil et al.\n");
	printf("All rights reserved. License: 2-clause BSD\n\n");
	printf("Usage: x16emu [option] ...\n\n");
	printf("-rom <rom.bin>\n");
	printf("\tOverride KERNAL/BASIC/* ROM file.\n");
	printf("-ram <ramsize>\n");
	printf("\tSpecify banked RAM size in KB (8, 16, 32, ..., 2048).\n");
	printf("\tThe default is 512.\n");
	printf("-nvram <nvram.bin>\n");
	printf("\tSpecify NVRAM image. By default, the machine starts with\n");
	printf("\tempty NVRAM and does not save it to disk.\n");
	printf("-keymap <keymap>\n");
	printf("\tStore a keyboard layout in the NVRAM's active profile, as the\n");
	printf("\tKERNAL's menu does; it overrides the one in -nvram's file.\n");
	printf("-sdcard <sdcard.img>\n");
	printf("\tSpecify SD card image (partition map + FAT32)\n");
	printf("-cart <crtfile.crt>\n");
	printf("\tLoads a specially-formatted cartridge file.\n");
	printf("-cartbin <romfile.bin>\n");
	printf("\tLoads a raw cartridge file starting at ROM bank 32. After\n");
	printf("\tloading, all of the affected banks will function as RAM.\n");
	printf("-serial\n");
	printf("\tConnect host fs through Serial Bus [experimental]\n");
	printf("-nohostieee / -nohostfs\n");
	printf("\tDisable HostFS through IEEE API interception.\n");
	printf("\tIEEE API HostFS is normally enabled unless -sdcard or\n");
	printf("\t-serial is specified.\n");
	printf("-hostfsdev <unit>\n");
	printf("\tSet the HostFS IEEE device number. Range 8-31. Default: %d.\n", ieee_unit);
	printf("-fsroot <directory>\n");
	printf("\tSpecify the host filesystem directory path which is to\n");
	printf("\tact as the emulated root directory of the Commander X16.\n");
	printf("\tDefault is the current working directory.\n");
	printf("-startin <directory>\n");
	printf("\tSpecify the host filesystem directory path that the\n");
	printf("\temulated filesystem starts in. Default is the current\n");
	printf("\tworking directory if it lies within the hierarchy of fsroot,\n");
	printf("\totherwise it defaults to fsroot itself.\n");
	printf("-hostkey <key>\n");
	printf("\tThe key that turns the keyboard into emulator commands:\n");
	printf("\thold it with R to reset, V to paste, F to go fullscreen,\n");
	printf("\tM to capture the mouse, F3 to save a state, F1 to load one,\n");
	printf("\t0-9 to pick a state slot, and so on; tap it alone to stay in\n");
	printf("\tcommand mode until the next tap or Esc. It and those keys\n");
	printf("\tnever reach the X16. Default: ScrollLock (Right Cmd on\n");
	printf("\tmacOS). Any SDL key name: \"Right Ctrl\", Pause, F13, Menu...\n");
	printf("-ctrlkeys\n");
	printf("\tAlso take the same commands as Ctrl+key (Cmd on macOS), as\n");
	printf("\tupstream does. The X16 then never sees those Ctrl keys.\n");
	printf("-noemucmdkeys\n");
	printf("\tDisable the -ctrlkeys commands. The host key still works.\n");
	printf("-capture\n");
	printf("\tStart emulator with mouse/keyboard captured.\n");
	printf("-nokeyboardcapture\n");
	printf("\tWhile in capture mode, causes the emulator not to intercept\n");
	printf("\tkeyboard combinations which are used by the operating system,\n");
	printf("\tsuch as Alt+Tab.\n");
	printf("-prg <app.prg>[,<load_addr>]\n");
	printf("\tLoad application from the *host filesystem* into RAM,\n");
	printf("\teven if an SD card is attached.\n");
	printf("\tThe override load address is hex without a prefix.\n");
	printf("-bas <app.txt>\n");
	printf("\tType a BASIC program in ASCII encoding on the keyboard.\n");
	printf("-run\n");
	printf("\tStart the -prg/-bas program using RUN\n");
	printf("-paste\n");
	printf("\tPaste the -prg/-bas/-run text into the keyboard buffer instead\n");
	printf("\tof typing it as keys (faster; the program then starts in a\n");
	printf("\tkeyboard state no real machine can be in).\n");
	printf("-warp\n");
	printf("\tEnable warp mode, run emulator as fast as possible.\n");
	printf("-rewind\n");
	printf("\tKeep rewind history, so the debugger can step back.\n");
	printf("-hidden\n");
	printf("\tCreate the emulator (and -imgui debugger) windows hidden.\n");
	printf("\tEverything still runs and renders; nothing appears on screen,\n");
	printf("\tand the picture is not copied to the hidden window, which saves\n");
	printf("\ttime per frame. Screenshots and -gif still see every frame.\n");
	printf("\tFor scripted runs and benchmarks. Unlike -headless, video,\n");
	printf("\taudio and the debugger all stay on.\n");
	printf("-bench <frames> [<warmup frames>]\n");
	printf("\tAfter the warm-up (default 600 frames), run <frames> emulated\n");
	printf("\tframes, print where the host's time went, and exit. Combine with\n");
	printf("\t-warp for throughput. With -uipanels, imgui.ini is neither read\n");
	printf("\tnor written, so the run is reproducible; without it, the run\n");
	printf("\tuses the imgui.ini in the working directory (your own layout).\n");
	printf("-profile <frames> [<warmup frames>]\n");
	printf("\tAfter the warm-up (default 600 frames), capture <frames> emulated\n");
	printf("\tframes, print where the guest's time went by routine, and exit.\n");
	printf("\tRoutines are named from the loaded debug info (-dbgfile).\n");
	printf("-profileout <prefix>\n");
	printf("\tWith -profile, also write <prefix>.folded (collapsed stacks, for\n");
	printf("\tspeedscope or flamegraph.pl) and <prefix>.json (rows and tree).\n");
	printf("-romsyms <dir>\n");
	printf("\tLoad the ROM's .sym files (kernal.sym, basic.sym, ...) from <dir>,\n");
	printf("\tto name ROM routines in profiles. Default: the folder of rom.bin.\n");
	printf("-profilerec <name,name,...>\n");
	printf("\tRecorders for -profile: hist (always), tree (default: who called\n");
	printf("\twhat), budget (work vs. waiting), vram (VRAM traffic), waterfall\n");
	printf("\t(every device write, per frame; with -profileout, a .trace.json\n");
	printf("\tfor ui.perfetto.dev).\n");
	printf("-inputscript <file>\n");
	printf("\tReplay joypad and keyboard input at set frames, one command per\n");
	printf("\tline: <frame> <command>, where <frame> is a frame number (1 is\n");
	printf("\tthe first) or +N (N frames after the previous line):\n");
	printf("\t  joy1..joy4 <button+button...>|none|off\n");
	printf("\t  key <name>    keydown <name>    keyup <name>\n");
	printf("\tButtons: up down left right a b x y start select l r. Keys take\n");
	printf("\tSDL names (Return, Space, Left Shift, F1). # starts a comment.\n");
	printf("\tA pad holds what it was last given; off returns it to the host.\n");
	printf("-input \"<frame> <command>; <frame> <command>; ...\"\n");
	printf("\tThe same, inline: ';' separates commands. -input, -inputscript\n");
	printf("\tand -autostart may be combined and repeated; events merge by frame.\n");
	printf("-autostart <frames>\n");
	printf("\tTap START on joystick 1 (held 6 frames, every 30) for the first\n");
	printf("\t<frames> frames, then let go. Shorthand for an input script.\n");
#ifdef HAS_IMGUI
	printf("-uipanels <name,name,...|all|none>\n");
	printf("\tOpen exactly these debugger panels (with -imgui).\n");
	printf("-uiiotrace\n");
	printf("\tWith -bench -uipanels, turn on I/O event capture (the I/O panel's\n");
	printf("\tlog) for VIA, YM2151, I2C, joysticks, SD and host files.\n");
#endif
	printf("-pastewarp\n");
	printf("\tEnable warp mode during pastes and while -prg/-bas/-run text is typed.\n");
	printf("-echo [{iso|raw}]\n");
	printf("\tPrint all KERNAL output to the host's stdout.\n");
	printf("\tBy default, everything but printable ASCII characters get\n");
	printf("\tescaped. \"iso\" will escape everything but non-printable\n");
	printf("\tISO-8859-15 characters and convert the output to UTF-8.\n");
	printf("\t\"raw\" will not do any substitutions.\n");
	printf("\tWith the BASIC statement \"LIST\", this can be used\n");
	printf("\tto detokenize a BASIC program.\n");
	printf("-log {K|S|V}...\n");
	printf("\tEnable logging of (K)eyboard, (S)peed, (V)ideo.\n");
	printf("\tMultiple characters are possible, e.g. -log KS\n");
	printf("-gif <file.gif>[,wait]\n");
	printf("\tRecord a gif for the video output.\n");
	printf("\tUse ,wait to start paused.\n");
	printf("\tPOKE $9FB5,2 to start recording.\n");
	printf("\tPOKE $9FB5,1 to capture a single frame.\n");
	printf("\tPOKE $9FB5,0 to pause.\n");
	printf("-wav <file.wav>[{,wait|,auto}]\n");
	printf("\tRecord a wav for the audio output.\n");
	printf("\tUse ,wait to start paused, or ,auto to start paused and automatically begin recording on the first non-zero audio signal.\n");
	printf("\tPOKE $9FB6,2 to automatically begin recording on the first non-zero audio signal.\n");
	printf("\tPOKE $9FB6,1 to begin recording immediately.\n");
	printf("\tPOKE $9FB6,0 to pause.\n");
	printf("-scale {1|2|3|4}\n");
	printf("\tScale output to an integer multiple of 640x480\n");
	printf("-quality {nearest|linear|best}\n");
	printf("\tScaling algorithm quality\n");
	printf("-render <driver|list>\n");
	printf("\tSelect the SDL render driver (e.g. direct3d12), or list available drivers.\n");
	printf("-widescreen\n");
	printf("\tStretch output to 16:9 resolution to mimic display of a widescreen monitor.\n");
	printf("-fullscreen\n");
	printf("\tStart up in fullscreen mode instead of in a window.\n");
	printf("-opacity (0.0,...,1.0)\n");
	printf("\tSet the opacity value (0.0 for transparent, 1.0 for opaque) of the window. (default: %.1f)\n", window_opacity);
	printf("-debug [<address>]\n");
	printf("\tEnable debugger. Optionally, set a breakpoint\n");
#ifdef HAS_IMGUI
	printf("-imgui\n");
	printf("\tOpen the graphical debugger in a second window: memory,\n");
	printf("\tdisassembly, CPU, VERA, source, breakpoints, symbols and call\n");
	printf("\tstack. Independent of -debug, and can be combined with it.\n");
#endif
	printf("-bp <address>\n");
	printf("\tArm a breakpoint before the first instruction runs. This is the\n");
	printf("\tonly way to stop inside something that is over before you could\n");
	printf("\tattach: start-up code, KERNAL or ROM routines, a program that runs\n");
	printf("\tfrom its load address. Unlike -debug's optional address it can be\n");
	printf("\trepeated. Usually paired with -imgui, so the machine is already\n");
	printf("\tstopped where you wanted it when the window appears.\n");
	printf("\tA breakpoint needs a debugger to resume from, so this opens -debug\n");
	printf("\tunless -imgui or -debugport is already providing one.\n");
	printf("\tAn address on its own applies whatever bank is mapped. To pin one\n");
	printf("\tbank of the $A000-$FFFF windows, write bb:aaaa, e.g. 05:A000 for\n");
	printf("\t$A000 in RAM bank 5. Below $A000 nothing is banked, so no bank may\n");
	printf("\tbe given.\n");
	printf("-wp <address>[,<length>]\n");
	printf("\tWatch memory: stop when the program writes to this address, or\n");
	printf("\tanywhere in <length> bytes from it. Takes the same address forms as\n");
	printf("\t-bp, can be repeated, and picks a debugger the same way.\n");
	printf("-dbgauto / -no-dbgauto\n");
	printf("\tPick up debug info for programs the running machine loads, not\n");
	printf("\tjust the one named by -dbgfile: when it LOADs a host file, read\n");
	printf("\tthe .dbg sitting beside it. On whenever the debugger is enabled.\n");
	printf("\tUse -no-dbgauto to suppress it: the file read is chosen by the\n");
	printf("\temulated program, and a .dbg can name source paths anywhere on\n");
	printf("\tthe host, so untrusted software is better run without it.\n");
	printf("-dbgfile <path>\n");
	printf("\tLoad a cc65 .dbg file, so addresses can be mapped back to source\n");
	printf("\tfiles and line numbers. Combine with -srcpath if the sources are not\n");
	printf("\tbeside the .dbg file.\n");
	printf("-srcpath <dir>\n");
	printf("\tAdd a directory to search for the source files a .dbg file names.\n");
	printf("\tCan be repeated.\n");
	printf("-debugport [port]\n");
	printf("\tServe the Debug Adapter Protocol on <port> (default %d), so an\n",
	       DEBUG_SERVER_DEFAULT_PORT);
	printf("\teditor can set breakpoints and step through source. The emulator\n");
	printf("\tkeeps running until a client sets a breakpoint that hits.\n");
	printf("-mcp [port]\n");
	printf("\tServe the Model Context Protocol so an agent can debug the machine.\n");
	printf("\tWith no port it uses stdin and stdout, for an agent that launches the\n");
	printf("\temulator: its own output moves to stderr, and it exits when the\n");
	printf("\tclient closes stdin. With a port it serves http://127.0.0.1:<port>/mcp\n");
	printf("\tfor an agent attaching to a running emulator, and refuses requests\n");
	printf("\tfrom web pages. After 10 idle minutes it releases what that agent set.\n");
	printf("-mcp-readonly\n");
	printf("\tWith -mcp, offer and accept only the tools that change nothing: no run\n");
	printf("\tcontrol, breakpoints, input, memory or register writes, or host files.\n");
	printf("-randram\n");
	printf("\t(deprecated, no effect)\n");
	printf("-seed <n>\n");
	printf("\tFill uninitialized RAM, VRAM and cartridge RAM from seed <n> (0-4294967295)\n");
	printf("\tinstead of the clock, so every run starts from the same bytes.\n");
	printf("-nohostjoy\n");
	printf("\tNever open a physical game controller; only the debugger's virtual\n");
	printf("\tjoysticks drive the ports.\n");
	printf("-deterministic\n");
	printf("\tTake nothing from the host that could change what the machine does:\n");
	printf("\t-seed 0 unless a seed is given, -nohostjoy, host keyboard and mouse\n");
	printf("\tignored, hostfs LOAD/SAVE cost no emulated time, the sound chips run at\n");
	printf("\ta fixed rate with or without an audio device, and neither -nvram nor\n");
	printf("\ta cartridge's NVRAM is written back. -rtc and -midi-in are refused.\n");
	printf("-zeroram\n");
	printf("\tSet all RAM to zero instead of uninitialized random values\n");
	printf("-wuninit\n");
	printf("\tPrints warning to stdout if uninitialized RAM is accessed\n");
	printf("-memorystats <file.txt>\n");
	printf("\tSaves memory access statistics to the given file when emulator exits\n");
	printf("-dump {C|R|B|V}...\n");
	printf("\tConfigure system dump: (C)PU, (R)AM, (B)anked-RAM, (V)RAM\n");
	printf("\tMultiple characters are possible, e.g. -dump CV ; Default: RB\n");
	printf("-joy1\n");
	printf("\tEnable binding a gamepad to SNES controller port 1\n");
	printf("-joy2\n");
	printf("\tEnable binding a gamepad to SNES controller port 2\n");
	printf("-joy3\n");
	printf("\tEnable binding a gamepad to SNES controller port 3\n");
	printf("-joy4\n");
	printf("\tEnable binding a gamepad to SNES controller port 4\n");
	printf("-sound <output device>\n");
	printf("\tSet the output device used for audio emulation\n");
	printf("\tIf output device is 'none', no audio is generated\n");
	printf("-abufs <number of audio buffers>\n");
	printf("\tSet the number of audio buffers used for playback.\n");
	printf("\tIf using HostFS, the default is 32, otherwise 8.\n");
	printf("\tIncreasing this will reduce stutter on slower computers,\n");
	printf("\tbut will increase audio latency.\n");
	printf("-rtc\n");
	printf("\tSet the real-time-clock to the current system time and date.\n");
	printf("-via2\n");
	printf("\tInstall the second VIA chip expansion at $9F10\n");
	printf("-testbench\n");
	printf("\tHeadless mode for unit testing with an external test runner\n");
	printf("-mhz <integer>\n");
	printf("\tRun the emulator with a system clock speed other than the default of\n");
	printf("\t8 MHz. Valid values are in the range of 1-40, inclusive. This option\n");
	printf("\tis meant mainly for benchmarking, and may not reflect accurate\n");
	printf("\thardware behavior.\n");
	printf("-midline-effects\n");
	printf("\tCompose each scanline as the beam advances. Register and palette\n");
	printf("\twrites split a line at the right pixel without it; this also covers\n");
	printf("\tpalette writes through the FX cache. Requires a fast host CPU and a\n");
	printf("\tRelease build; a Debug build falls behind real time with it.\n");
	printf("-hw-exact\n");
	printf("\tEverything as on hardware that costs host CPU and is off by default:\n");
	printf("\tfor now -midline-effects.\n");
	printf("-clock-drift <ppm>\n");
	printf("\tRun the CPU this many parts per million fast against VERA, whose\n");
	printf("\tclock is a separate oscillator on hardware: about 8 on the board\n");
	printf("\tmeasured. SCANLINE then reads torn now and then, as on hardware. The\n");
	printf("\tdefault, 0, meets every frame at the same CPU cycle.\n");
	printf("-disable-ym2151-irq\n");
	printf("\tDisconnect the YM2151 IRQ from the emulated CPU, which hardware does\n");
	printf("\tnot. Less host CPU: the YM2151 is otherwise rendered every instruction.\n");
	printf("\t-enable-ym2151-irq is accepted and does nothing.\n");
	printf("-c02\n");
	printf("\tRun the emulator under an emulated 65C02 (default)\n");
	printf("-c816\n");
	printf("\tRun the emulator under an emulated 65C816\n");
	printf("\tThis option is experimental.\n");
	printf("-rockwell\n");
	printf("\tSuppress warning emitted when encountering a Rockwell extension on the 65C02\n");
	printf("-longpwron\n");
	printf("\tSimulate a long press of the power button at system power-on.\n");
#ifdef HAS_FLUIDSYNTH
	printf("-midicard [<address>]\n");
	printf("\tInstall a serial MIDI card at the specified address, or at $9F60 by default.\n");
	printf("\tThe -sf2 option must be specified along with this option.\n");
	printf("-sf2 <SoundFont filename>\n");
	printf("\tInitialize MIDI synth with the specified SoundFont.\n");
	printf("\tThe -midicard option must be specified along with this option.\n");
	printf("-midi-in\n");
	printf("\tConnect the system MIDI input devices to the input of the first UART\n");
	printf("\tof the emulated MIDI card. The -midicard option is required for this\n");
	printf("\toption to have any effect.\n");
#endif
#ifdef TRACE
	printf("-trace [<address>]\n");
	printf("\tPrint instruction trace. Optionally, a trigger address\n");
	printf("\tcan be specified.\n");
#endif
	printf("-version\n");
	printf("\tPrint additional version information of the emulator and ROM.\n");
	printf("\n");
	exit(1);
}

void
usage_keymap()
{
	printf("The following keymaps are supported:\n");
	for (int i = 0; i < sizeof(keymaps)/sizeof(*keymaps); i++) {
		printf("\t%s\n", keymaps[i]);
	}
	exit(1);
}

void no_fluidsynth_warning(void)
{
	static bool already_warned;

	if (!already_warned) {
		fprintf(stderr, "\nWarning: x16emu was built without FluidSynth support,\n");
		fprintf(stderr, "so the MIDI synth will be inoperative.\n\n");
#if defined(__linux__)
		fprintf(stderr, "To build x16emu with fluidsynth support, you distro may\n");
		fprintf(stderr, "have a libfluidsynth-dev or fluidsynth-devel package that\n");
		fprintf(stderr, "needs to be installed before building x16emu.\n\n");
#elif defined(__APPLE__)
		fprintf(stderr, "To build x16emu with fluidsynth support,\n");
		fprintf(stderr, "install the homebrew package fluid-synth before\n");
		fprintf(stderr, "building x16emu.\n\n");
#elif defined(_WIN64)
		fprintf(stderr, "To build x16emu with fluidsynth support under MSYS2,\n");
		fprintf(stderr, "install the mingw-w64-x86_64-fluidsynth package before\n");
		fprintf(stderr, "building x16emu.\n\n");
#elif defined(_WIN32)
		fprintf(stderr, "To build x16emu with fluidsynth support under MSYS2,\n");
		fprintf(stderr, "install the mingw-w64-i686-fluidsynth package before\n");
		fprintf(stderr, "building x16emu.\n\n");
#endif
		fprintf(stderr, "Then rebuild x16emu from scratch.\n");
		already_warned = true;
	}
}

// The CMDR-DOS name of a file on the SD card with the same name and bytes as
// the -prg file ("NAME.PRG" or "//DIR/:NAME.PRG"), so -prg loads it from the
// card as a person would. Empty when the card has no such file.
static char prg_card_name[512];

static bool
prg_on_card(SDL_RWops *f, const char *host_path)
{
	prg_card_name[0] = 0;
	if (!sdcard_fat_ready()) return false;
	const char *base = host_path;
	for (const char *p = host_path; *p; p++) {
		if (*p == '/' || *p == '\\') base = p + 1;
	}
	Sint64 size = SDL_RWsize(f);
	if (size <= 0 || size > 0x200000) return false;
	uint8_t *host = malloc((size_t)size), *card = malloc((size_t)size);
	bool found = false, differs = false;
	if (host && card && SDL_RWread(f, host, 1, (size_t)size) == (size_t)size) {
		for (int i = 0; i < sdcard_fat_file_count() && !found; i++) {
			const sdcard_fat_file_t *e = sdcard_fat_file_at(i);
			const char *slash = strrchr(e->path, '/');
			const char *name = slash ? slash + 1 : e->path;
			if (e->is_dir || SDL_strcasecmp(name, base)) continue;
			if (e->size != (uint32_t)size || !sdcard_fat_read(e, card, (uint32_t)size) ||
			    memcmp(host, card, (size_t)size)) {
				differs = true;
				continue;
			}
			size_t dirlen = (size_t)(name - e->path);
			if (dirlen <= 1) {
				snprintf(prg_card_name, sizeof prg_card_name, "%s", name);
			} else {
				snprintf(prg_card_name, sizeof prg_card_name, "/%.*s:%s", (int)dirlen, e->path, name);
			}
			found = true;
		}
	}
	SDL_RWseek(f, 0, RW_SEEK_SET);
	free(host);
	free(card);
	if (found) {
		printf("Loading %s from the SD card.\n", prg_card_name);
	} else if (differs) {
		printf("The SD card's %s differs from %s; loading the host file.\n", base, host_path);
	}
	return found;
}

int
main(int argc, char **argv)
{
	char *rom_filename = "rom.bin";
	char rom_path_data[PATH_MAX];

	char *rom_path = rom_path_data;
	char *prg_path = NULL;
	char *bas_path = NULL;
	char *sf2_path = NULL;
	char *sdcard_path = NULL;
	bool run_test = false;
	int test_number = 0;
	int audio_buffers = 8;
	bool zeroram = false;
	bool audio_buffers_set = false;
	bool hostfs_set = false;

	const char *audio_dev_name = NULL;

	// Before anything can print: under -mcp, stdout carries the protocol.
#ifdef HAS_DAP
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-mcp")) {
			// With a port it is HTTP, stdout stays as it was, and it starts
			// with the other flags below.
			if (i + 1 < argc && argv[i + 1][0] != '-')
				break;
			if (mcp_server_init_stdio() != 0) {
				fprintf(stderr, "Failed to start the MCP server\n");
				return 1;
			}
			break;
		}
	}
#endif

	run_after_load = false;

	char *base_path = SDL_GetBasePath();

	// This causes the emulator to load ROM data from the executable's directory when
	// no ROM file is specified on the command line.
	memcpy(rom_path, base_path, strlen(base_path) + 1);
	strncpy(rom_path + strlen(rom_path), rom_filename, PATH_MAX - strlen(rom_path));
	memory_randomize_ram(true);

	argc--;
	argv++;

	// Unset until an explicit flag says otherwise, so the default below can
	// follow the debugger rather than the order of the arguments.
	int dbg_auto_opt = -1;

	// Whether -bp or -wp asked for something to be armed before the machine
	// starts. Which front end ends up driving it is decided after parsing, so
	// the answer does not depend on the order the flags were written in.
	bool cli_stops_requested = false;

	while (argc > 0) {
		if (!strcmp(argv[0], "-rom")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			rom_path = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-ram")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			int kb = atoi(argv[0]);
			if (!((kb & 7)==0) || kb < 8 || kb > 2048) {
				printf("-ram value must be a multiple of 8 in the range of 8-2048.\n");
				exit(1);
			}
			num_ram_banks = kb /8;
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-keymap")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage_keymap();
			}
			bool found = false;
			for (int i = 0; i < sizeof(keymaps)/sizeof(*keymaps); i++) {
				if (!strcmp(argv[0], keymaps[i])) {
					found = true;
					keymap = i;
					keymap_set = true;
				}
			}
			if (!found) {
				usage_keymap();
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-prg")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			prg_path = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-midicard")) {
#ifndef HAS_FLUIDSYNTH
			no_fluidsynth_warning();
#endif
			argc--;
			argv++;
			has_midi_card = true;
			if (argc && argv[0][0] != '-') {
				midi_card_addr = 0x9f00 | ((uint16_t)strtol(argv[0], NULL, 16) & 0xff);
				midi_card_addr &= 0xfff0;
				argc--;
				argv++;
			} else {
				midi_card_addr = 0x9f60;
			}
		} else if (!strcmp(argv[0], "-sf2")) {
#ifndef HAS_FLUIDSYNTH
			no_fluidsynth_warning();
#endif
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			sf2_path = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-midi-in")) {
#ifndef HAS_FLUIDSYNTH
			no_fluidsynth_warning();
#endif
			argc--;
			argv++;
			fs_midi_in_connect = true;
		} else if (!strcmp(argv[0], "-run")) {
			argc--;
			argv++;
			run_after_load = true;
		} else if (!strcmp(argv[0], "-bas")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			bas_path = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-test")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			test_number = atoi(argv[0]);
			run_test = true;
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-nvram")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			nvram_path = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-sdcard")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			sdcard_path = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-cart")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			cartridge_path = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-cartbin")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			cartridge_new();
			cartridge_define_bank_range(32, 255, CART_BANK_UNINITIALIZED_RAM);
			cartridge_import_files(argv, 1, 32, CART_BANK_INITIALIZED_RAM, 0);
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-warp")) {
			argc--;
			argv++;
			warp_mode = true;
		} else if (!strcmp(argv[0], "-rewind")) {
			argc--;
			argv++;
			keyframes_host_set_enabled(true);
		} else if (!strcmp(argv[0], "-hidden")) {
			argc--;
			argv++;
			hidden_windows = true;
		} else if (!strcmp(argv[0], "-bench")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			bench_frames = (uint32_t)strtoul(argv[0], NULL, 10);
			argc--;
			argv++;
			if (argc && argv[0][0] != '-') {
				bench_warmup = (uint32_t)strtoul(argv[0], NULL, 10);
				argc--;
				argv++;
			}
		} else if (!strcmp(argv[0], "-autostart")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			input_add_autostart((uint32_t)strtoul(argv[0], NULL, 10));
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-inputscript")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			input_add_file(argv[0]);
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-input")) {
			argc--;
			argv++;
			if (!argc) {
				usage();
			}
			input_add_text(argv[0], "-input");
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-profile")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			capture_cli_frames = (uint32_t)strtoul(argv[0], NULL, 10);
			argc--;
			argv++;
			if (argc && argv[0][0] != '-') {
				capture_cli_warmup = (uint32_t)strtoul(argv[0], NULL, 10);
				argc--;
				argv++;
			}
		} else if (!strcmp(argv[0], "-profileout")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			profile_out = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-romsyms")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			rom_syms_dir = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-profilerec")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			capture_cli_recorders = CAP_REC_HIST;
			char list[128];
			snprintf(list, sizeof list, "%s", argv[0]);
			for (char *tok = strtok(list, ","); tok; tok = strtok(NULL, ",")) {
				const uint32_t bit = profile_session_recorder_bit(tok);
				if (!bit) {
					fprintf(stderr, "-profilerec: unknown recorder '%s' (hist, tree, budget, vram, waterfall)\n", tok);
					exit(1);
				}
				capture_cli_recorders |= bit;
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-uipanels") || !strcmp(argv[0], "-uiiotrace")) {
#ifdef HAS_IMGUI
			const bool panels = !strcmp(argv[0], "-uipanels");
			argc--;
			argv++;
			if (panels) {
				if (!argc) {
					usage();
				}
				bench_ui_panels = !strcmp(argv[0], "none") ? "" : argv[0];
				argc--;
				argv++;
			} else {
				bench_ui_iotrace = true;
			}
#else
			// Same as -imgui: fail loudly rather than ignore a debugger flag.
			printf("This build has no graphical debugger; %s is unavailable.\n", argv[0]);
			exit(1);
#endif
		} else if (!strcmp(argv[0], "-pastewarp")) {
			argc--;
			argv++;
			warp_pastes = true;
		} else if (!strcmp(argv[0], "-paste")) {
			argc--;
			argv++;
			paste_start_text = true;
		} else if (!strcmp(argv[0], "-echo")) {
			argc--;
			argv++;
			if (argc && argv[0][0] != '-') {
				if (!strcmp(argv[0], "raw")) {
					echo_mode = ECHO_MODE_RAW;
				} else if (!strcmp(argv[0], "iso")) {
						echo_mode = ECHO_MODE_ISO;
				} else {
					usage();
				}
				argc--;
				argv++;
			} else {
				echo_mode = ECHO_MODE_COOKED;
			}
		} else if (!strcmp(argv[0], "-log")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			for (char *p = argv[0]; *p; p++) {
				switch (tolower(*p)) {
					case 'k':
						log_keyboard = true;
						break;
					case 's':
						log_speed = true;
						break;
					case 'v':
						log_video = true;
						break;
					default:
						usage();
				}
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-dump")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			dump_cpu = false;
			dump_ram = false;
			dump_bank = false;
			dump_vram = false;
			for (char *p = argv[0]; *p; p++) {
				switch (tolower(*p)) {
					case 'c':
						dump_cpu = true;
						break;
					case 'r':
						dump_ram = true;
						break;
					case 'b':
						dump_bank = true;
						break;
					case 'v':
						dump_vram = true;
						break;
					default:
						usage();
				}
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-gif")) {
			argc--;
			argv++;
			// set up for recording
			record_gif = RECORD_GIF_PAUSED;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			gif_path = argv[0];
			argv++;
			argc--;
		} else if (!strcmp(argv[0], "-wav")) {
			argc--;
			argv++;
			// set up for recording
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			wav_path = argv[0];
			argv++;
			argc--;
		} else if (!strcmp(argv[0], "-debug")) {
			argc--;
			argv++;
			debugger_enabled = true;
			debug_window_enabled = true;
			if (argc && argv[0][0] != '-') {
				// Adds rather than replaces, so it composes with -bp instead of
				// depending on which came first on the command line.
				struct breakpoint bp = { 0 };
				if (!parse_breakpoint_arg(argv[0], &bp)) {
					usage();
				}
				if (debug_bp_add_for(bp, DEBUG_OWNER_CLI) == DEBUG_ADD_FULL) {
					fprintf(stderr, "Out of memory adding breakpoint: %s\n", argv[0]);
					usage();
				}
				argc--;
				argv++;
			}
		} else if (!strcmp(argv[0], "-imgui")) {
			argc--;
			argv++;
#ifdef HAS_IMGUI
			imgui_debugger_enabled = true;
#else
			// Fail loudly rather than starting with a flag that silently does
			// nothing: this build was configured with -DENABLE_IMGUI=OFF.
			printf("This build has no graphical debugger; -imgui is unavailable.\n");
			exit(1);
#endif
		} else if (!strcmp(argv[0], "-bp")) {
			argc--;
			argv++;
			debugger_enabled = true;
			cli_stops_requested = true;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			{
				struct breakpoint bp = { 0 };
				if (!parse_breakpoint_arg(argv[0], &bp)) {
					usage();
				}
				if (debug_bp_add_for(bp, DEBUG_OWNER_CLI) == DEBUG_ADD_FULL) {
					fprintf(stderr, "Out of memory adding breakpoint: %s\n", argv[0]);
					usage();
				}
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-wp")) {
			argc--;
			argv++;
			debugger_enabled = true;
			cli_stops_requested = true;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			{
				// address[,length] -- the length is optional and defaults to a
				// single byte.
				char spec[64];
				if (strlen(argv[0]) >= sizeof(spec)) {
					// Truncating would parse a different address than the one
					// that was typed, and say nothing about it.
					fprintf(stderr, "Not a valid watch spec: %s\n", argv[0]);
					usage();
				}
				strcpy(spec, argv[0]);

				unsigned long len   = 1;
				char         *comma = strchr(spec, ',');
				if (comma) {
					*comma = '\0';
					char *lend = NULL;
					len = strtoul(comma + 1, &lend, 0);
					if (lend == comma + 1 || *lend != '\0' || len == 0 || len > 0xFFFF) {
						fprintf(stderr, "Not a valid watch length (1-65535): %s\n", comma + 1);
						usage();
					}
				}

				struct breakpoint wp = { 0 };
				if (!parse_breakpoint_arg(spec, &wp)) {
					usage();
				}
				// A duplicate and a full table used to be one answer, so the
				// message had to guess at both. They are distinct now.
				if (debug_wp_add_for((uint16_t)wp.pc, (uint16_t)len, wp.x16Bank,
				                     DEBUG_OWNER_CLI) == DEBUG_ADD_FULL) {
					fprintf(stderr, "Could not add watchpoint (no more than %d): %s\n",
					        MAX_WATCHPOINTS, argv[0]);
					usage();
				}
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-dbgauto")) {
			argc--;
			argv++;
			dbg_auto_opt = 1;
		} else if (!strcmp(argv[0], "-no-dbgauto")) {
			argc--;
			argv++;
			dbg_auto_opt = 0;
		} else if (!strcmp(argv[0], "-debugport")) {
			argc--;
			argv++;
			// The breakpoint machinery lives behind debugger_enabled, and a DAP
			// client needs it whether or not the SDL debug window is up. It is
			// deliberately NOT debug_window_enabled: there is no local UI here,
			// which is what lets the server resume the machine when its client
			// disconnects rather than leaving it halted with nobody to drive it.
			debugger_enabled = true;
			int port = DEBUG_SERVER_DEFAULT_PORT;
			if (argc && argv[0][0] != '-') {
				port = atoi(argv[0]);
				argc--;
				argv++;
			}
#ifdef HAS_DAP
			// The CPU keeps running; a client attaches when it is ready, and
			// breakpoints it sets are what stop execution.
			if (debug_server_init(port) != 0) {
				fprintf(stderr, "Failed to start debug server on port %d\n", port);
				return 1;
			}
#else
			(void)port;
			fprintf(stderr, "-debugport requires a build with the DAP server "
			                "(cJSON was not available at configure time)\n");
			return 1;
#endif
		} else if (!strcmp(argv[0], "-mcp")) {
			argc--;
			argv++;
#ifdef HAS_DAP
			// As with -debugport, this is the breakpoint machinery and
			// deliberately not a local debugger UI.
			debugger_enabled = true;
			if (argc && argv[0][0] != '-') {
				char *end = NULL;
				const long port = strtol(argv[0], &end, 10);
				if (end == argv[0] || *end || port < 1 || port > 65535) {
					fprintf(stderr, "-mcp takes a port number from 1 to 65535\n");
					return 1;
				}
				if (mcp_server_init_http((int)port) != 0) {
					fprintf(stderr, "Failed to start the MCP server on port %ld\n", port);
					return 1;
				}
				argc--;
				argv++;
			}
#else
			fprintf(stderr, "-mcp requires a build with the DAP server "
			                "(cJSON was not available at configure time)\n");
			return 1;
#endif
		} else if (!strcmp(argv[0], "-mcp-readonly")) {
			argc--;
			argv++;
#ifdef HAS_DAP
			mcp_server_set_readonly(true);
#else
			fprintf(stderr, "-mcp-readonly requires a build with the DAP server "
			                "(cJSON was not available at configure time)\n");
			return 1;
#endif
		} else if (!strcmp(argv[0], "-dbgfile")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				fprintf(stderr, "-dbgfile requires a file path\n");
				return 1;
			}
			if (dbg_info_load(argv[0]) != 0) {
				fprintf(stderr, "Warning: failed to load debug info from '%s'\n", argv[0]);
			} else {
				// Make the .dbg's own directory a source-search root.
				source_view_add_path(dbg_info_get_dbg_dir());
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-srcpath")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				fprintf(stderr, "-srcpath requires a directory path\n");
				return 1;
			}
			source_view_add_path(argv[0]);
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-seed")) {
			argc--;
			argv++;
			char *end = NULL;
			const unsigned long long v = argc ? strtoull(argv[0], &end, 0) : 0;
			if (!argc || !end || *end || end == argv[0] || v > 0xFFFFFFFFULL) {
				fprintf(stderr, "-seed needs a number from 0 to 4294967295.\n");
				exit(1);
			}
			random_seed = (uint32_t)v;
			random_seed_set = true;
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-nohostjoy")) {
			argc--;
			argv++;
			no_host_joysticks = true;
		} else if (!strcmp(argv[0], "-deterministic")) {
			argc--;
			argv++;
			deterministic_mode = true;
		} else if (!strcmp(argv[0], "-randram")) {
			/* this operation has no effect anymore, randomizing the Ram is now default */
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-zeroram")) {
			argc--;
			argv++;
			memory_randomize_ram(false);
			zeroram = true;
		} else if (!strcmp(argv[0], "-wuninit")) {
			argc--;
			argv++;
			memory_report_uninitialized_access(true);
		} else if (!strcmp(argv[0], "-memorystats")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			memory_report_usage_statistics(argv[0]);
			argv++;
			argc--;
		} else if (!strcmp(argv[0], "-joy1")) {
			argc--;
			argv++;
			Joystick_slots_enabled[0] = true;
		} else if (!strcmp(argv[0], "-joy2")){
			argc--;
			argv++;
			Joystick_slots_enabled[1] = true;
		} else if (!strcmp(argv[0], "-joy3")) {
			argc--;
			argv++;
			Joystick_slots_enabled[2] = true;
		} else if (!strcmp(argv[0], "-joy4")) {
			argc--;
			argv++;
			Joystick_slots_enabled[3] = true;
#ifdef TRACE
		} else if (!strcmp(argv[0], "-trace")) {
			argc--;
			argv++;
			if (argc && argv[0][0] != '-') {
				trace_mode = false;
				trace_address = (uint16_t)strtol(argv[0], NULL, 16);
				argc--;
				argv++;
			} else {
				trace_mode = true;
				trace_address = 0;
			}
#endif
		} else if (!strcmp(argv[0], "-scale")) {
			argc--;
			argv++;
			if(!argc || argv[0][0] == '-') {
				usage();
			}
			for(char *p = argv[0]; *p; p++) {
				switch(tolower(*p)) {
				case '1':
					window_scale = 1;
					break;
				case '2':
					window_scale = 2;
					break;
				case '3':
					window_scale = 3;
					break;
				case '4':
					window_scale = 4;
					break;
				default:
					usage();
				}
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-quality")) {
			argc--;
			argv++;
			if(!argc || argv[0][0] == '-') {
				usage();
			}
			if (!strcmp(argv[0], "nearest") ||
				!strcmp(argv[0], "linear") ||
				!strcmp(argv[0], "best")) {
				scale_quality = argv[0];
			} else {
				usage();
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-render")) {
			argc--;
			argv++;
			if (!argc || !argv[0][0] || argv[0][0] == '-') {
				usage();
			}
			render_driver = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-widescreen")) {
			argc--;
			argv++;
			screen_x_scale = 4.0f/3.0f;
		} else if (!strcmp(argv[0], "-fullscreen")) {
			argc--;
			argv++;
			fullscreen = true;
		} else if (!strcmp(argv[0], "-opacity")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			window_opacity = strtof(argv[0], NULL);
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-sound")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				audio_usage();
			}
			audio_dev_name = argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-abufs")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			audio_buffers = (int)strtol(argv[0], NULL, 10);
			audio_buffers_set = true;
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-rtc")) {
			argc--;
			argv++;
			set_system_time = true;
		} else if (!strcmp(argv[0], "-serial")) {
			argc--;
			argv++;
			has_serial = true;
		} else if (!strcmp(argv[0], "-nohostieee") || !strcmp(argv[0], "-nohostfs")) {
			argc--;
			argv++;
			no_ieee_intercept = true;
			hostfs_set = false;
			using_hostfs = false;
		} else if (!strcmp(argv[0], "-hostfsdev")){
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			ieee_unit = (uint8_t)strtol(argv[0], NULL, 10);
			if (ieee_unit < 8 || ieee_unit > 31) {
				usage();
			}
			hostfs_set = true;
			using_hostfs = true;
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-fsroot")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			fsroot_path = (uint8_t *)argv[0];
			fsroot_given = true;
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-startin")) {
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			startin_path = (uint8_t *)argv[0];
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-hostkey")) {
			argc--;
			argv++;
			if (!argc) {
				usage();
			}
			if (!video_set_host_key(argv[0], true)) {
				fprintf(stderr, "-hostkey: no key is called \"%s\"\n", argv[0]);
				exit(1);
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-ctrlkeys")) {
			argc--;
			argv++;
			video_set_ctrl_shortcuts(true, true);
		} else if (!strcmp(argv[0], "-noemucmdkeys")) {
			argc--;
			argv++;
			disable_emu_cmd_keys = true;
		} else if (!strcmp(argv[0], "-capture")) {
			argc--;
			argv++;
			grab_mouse = true;
		} else if (!strcmp(argv[0], "-longpwron")) {
			argc--;
			argv++;
			pwr_long_press = true;
		} else if (!strcmp(argv[0], "-nokeyboardcapture")) {
			argc--;
			argv++;
			no_keyboard_capture = true;
		} else if (!strcmp(argv[0], "-via2")) {
			argc--;
			argv++;
			has_via2 = true;
		} else if (!strcmp(argv[0], "-version")){
			printf("%s", VER_INFO);
#ifdef GIT_REV
			printf(" "GIT_REV"\n");
#else
			printf("\n");
#endif
			argc--;
			argv++;
			exit(0);
		} else if (!strcmp(argv[0], "-testbench")){
			printf("Testbench mode...\n");
			fflush(stdout);
			argc--;
			argv++;
			testbench=true;
			headless=true;
		} else if (!strcmp(argv[0], "-mhz")){
			argc--;
			argv++;
			if (!argc || argv[0][0] == '-') {
				usage();
			}
			MHZ = (uint8_t)strtol(argv[0], NULL, 10);
			if (MHZ < 1 || MHZ > 40) {
				usage();
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-enable-ym2151-irq")){
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-midline-effects") || !strcmp(argv[0], "-hw-exact")){
			argc--;
			argv++;
			enable_midline = true;
		} else if (!strcmp(argv[0], "-clock-drift")){
			argc--;
			argv++;
			char *end = NULL;
			if (argc) {
				clock_drift_ppm = strtof(argv[0], &end);
			}
			if (!argc || end == argv[0] || *end || !(fabsf(clock_drift_ppm) <= 1000)) {
				usage();
			}
			argc--;
			argv++;
		} else if (!strcmp(argv[0], "-disable-ym2151-irq")){
			argc--;
			argv++;
			ym2151_irq_support = false;
		} else if (!strcmp(argv[0], "-c816")){
			argc--;
			argv++;
			regs.is65c816 = true;
			is_gen2 = false;
		} else if (!strcmp(argv[0], "-c02")){
			argc--;
			argv++;
			regs.is65c816 = false;
			is_gen2 = false;
		} else if (!strcmp(argv[0], "-gs")) {
			argc--;
			argv++;
			regs.is65c816 = true;
			is_gen2 = true;
		}
		else if (!strcmp(argv[0], "-rockwell")){
			argc--;
			argv++;
			warn_rockwell = false;
		} else {
			usage();
		}
	}

	// SDL exposes its compiled-in renderer table before video initialization,
	// so listing drivers does not require a ROM or a working display.
	if (render_driver && !strcmp(render_driver, "list")) {
		print_render_drivers();
		SDL_free(base_path);
		return 0;
	}

	// A breakpoint needs a front end that can resume the machine. Without one
	// the first stop is the last: the emulator halts and nothing is listening
	// for a key or a client to start it again.
	//
	// So -bp and -wp *require* a debugger rather than choosing one. They used
	// to switch the text debugger on directly, which was right when it was the
	// only one -- but it meant `-imgui -bp` opened the text overlay over the
	// graphical debugger the user actually asked for, and `-debugport -bp`
	// opened a window on a run that was meant to be headless. Deciding here
	// rather than in the flag handler also makes it independent of the order
	// the flags were written in.
	if (cli_stops_requested && !debug_window_enabled && !imgui_debugger_enabled
	    && !debug_server_is_enabled()) {
		debug_window_enabled = true;
	}

	// Follows the debugger unless asked otherwise, which is where it sat before
	// it became a flag: someone debugging wants symbols for what they load, and
	// someone just running a game gains nothing from reading .dbg files. A
	// policy rather than a snapshot, because the running machine can switch the
	// debugger on itself (emu_write register 0).
	//
	// Either debugger counts. The graphical one's Source and Symbols panels are
	// exactly the things that need this, and gating on -debug alone left them
	// permanently empty under -imgui.
	dbg_load_note_debugger(debugger_enabled || imgui_debugger_enabled);
	dbg_load_set_policy(dbg_auto_opt);

	if (is_gen2) {
		num_banks = NUM_MAX_BANKS;
		num_ram_banks = NUM_MAX_RAM_BANKS;
	}

	SDL_RWops *f = SDL_RWFromFile(rom_path, "rb");
	if (!f) {
		printf("Cannot open %s!\n", rom_path);
		exit(1);
	}
	size_t rom_size = SDL_RWread(f, ROM, ROM_SIZE, 1);
	(void)rom_size;
	SDL_RWclose(f);

	// The ROM's .sym files, for naming ROM time in profiles. A release ships
	// them beside rom.bin; quietly none if they are not there.
	{
		char dir[PATH_MAX];
		if (rom_syms_dir) {
			snprintf(dir, sizeof dir, "%s", rom_syms_dir);
		} else {
			snprintf(dir, sizeof dir, "%s", rom_path);
			char *slash = strrchr(dir, '/');
			char *bslash = strrchr(dir, '\\');
			if (bslash && (!slash || bslash > slash))
				slash = bslash;
			if (slash)
				slash[1] = 0;
			else
				snprintf(dir, sizeof dir, ".");
		}
		const int n = rom_syms_load_dir(dir);
		if (rom_syms_dir && !n)
			fprintf(stderr, "-romsyms: no ROM .sym files in %s\n", dir);
	}

	// Before anything initializes, so every fill and device sees the settings.
	if (deterministic_mode) {
		if (set_system_time) {
			fprintf(stderr, "-rtc sets the clock from the host; it cannot be used with -deterministic.\n");
			exit(1);
		}
		if (fs_midi_in_connect) {
			fprintf(stderr, "-midi-in takes input from the host; it cannot be used with -deterministic.\n");
			exit(1);
		}
		random_seed_set   = true;   // random_seed is 0 unless -seed gave one
		no_host_joysticks = true;
	}
	if (random_seed_set) {
		memory_set_random_seed(random_seed);
		video_set_random_seed(random_seed);
		cartridge_set_random_seed(random_seed);
	}
	joystick_set_ignore_host(no_host_joysticks);
	video_set_ignore_host_input(deterministic_mode);
	audio_set_deterministic(deterministic_mode);

	if (nvram_path) {
		SDL_RWops *f = SDL_RWFromFile(nvram_path, "rb");
		if (f) {
			SDL_RWread(f, nvram, 1, sizeof(nvram));
			SDL_RWclose(f);
		}
	}
	if (keymap_set) {
		rtc_set_nvram_keymap(keymap);
	}

	if (sdcard_path) {
		sdcard_set_path(sdcard_path);
		if (!hostfs_set) {
			using_hostfs = false;
		}
	}

	if (using_hostfs && !audio_buffers_set) {
#ifdef __EMSCRIPTEN__
		audio_buffers = 8; // wasm has larger buffers in audio.c, so we keep it 8 even w/ HostFS
#else
		audio_buffers = 32;
#endif
	}

	if (sf2_path && has_midi_card) {
		if (midi_card_addr < 0x9f60) {
			fprintf(stderr, "Warning: Serial MIDI card address must be in the range of 9F60-9FF0\n");
		} else {
			midi_init();
			midi_load_sf2((uint8_t *)sf2_path);
		}
	} else if (sf2_path || has_midi_card) {
		fprintf(stderr, "Warning: -sf2 and -midicard must be specified together in order to enable the MIDI synth.\n");
		has_midi_card = false;
	}

	if (cartridge_path) {
		if (!cartridge_load(cartridge_path, !zeroram)) {
			printf("Cannot open %s!\n", cartridge_path);
			exit(1);
		}
	}

	state_slots_set_program(prg_path); // before the ",address" is cut off
	prg_override_start = -1;
	if (prg_path) {
		char *comma = strchr(prg_path, ',');
		if (comma) {
			prg_override_start = (uint16_t)strtol(comma + 1, NULL, 16);
			*comma = 0;
		}

		prg_file = SDL_RWFromFile(prg_path, "rb");
		if (!prg_file) {
			printf("Cannot open %s!\n", prg_path);
			exit(1);
		}
		// Recorded here because the file layer never resolves a name for this
		// one: it is handed the open handle instead. The comma-separated load
		// address, if there was one, has already been stripped above.
		dbg_load_set_prg_path(prg_path);

		if (sdcard_attached && !using_hostfs && prg_on_card(prg_file, prg_path)) {
			// Device 8 is the card from power-on: no host filesystem at all.
			prg_finished_loading = true;
		}
	}

	if (bas_path) {
		SDL_RWops *bas_file = SDL_RWFromFile(bas_path, "r");
		if (!bas_file) {
			printf("Cannot open %s!\n", bas_path);
			exit(1);
		}
		paste_text = paste_text_data;
		size_t paste_size = SDL_RWread(bas_file, paste_text, 1, sizeof(paste_text_data) - 1);
		if (run_after_load) {
			strncpy(paste_text + paste_size, "\rRUN\r", sizeof(paste_text_data) - paste_size);
		} else {
			paste_text[paste_size] = 0;
		}
		SDL_RWclose(bas_file);
	}

	if (run_test) {
		paste_text = paste_text_data;
		snprintf(paste_text, sizeof(paste_text_data), "TEST %d\r", test_number);
	}

#ifdef SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR
	// Don't disable compositing (on KDE for example)
	// Available since SDL 2.0.8
	SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
#endif
#ifdef __EMSCRIPTEN__
	emscripten_set_main_loop(emscripten_main_loop, 0, 0);
#endif
#ifdef HAS_DAP
	// -testbench takes its commands from stdin and holds the machine while it
	// waits for them, so an MCP client would share that pipe or never be answered.
	if (testbench && mcp_server_is_enabled()) {
		fprintf(stderr, "-mcp cannot be combined with -testbench\n");
		return 1;
	}
	if (mcp_server_is_readonly() && !mcp_server_is_enabled()) {
		fprintf(stderr, "-mcp-readonly needs -mcp\n");
		return 1;
	}
#endif

	DEBUGInstallWatchHooks();

	// The graphical debugger needs a window, and headless mode never opens one:
	// video_init() below is skipped entirely, so the self-disable inside it
	// never runs. Clearing the flag here keeps the invariant the rest of the
	// code relies on -- the flag is set only if the window exists -- true on
	// this path as well as on the creation-failure path. Left set, the emulator
	// loop routes through DEBUGGetCurrentStatus(), and a breakpoint parks the
	// machine in DMODE_STOP with no window, no events and nothing able to
	// resume it: a silent spin at 100% of a core. (STP is handled separately --
	// stop6502() reports it to the testbench harness instead of stopping.)
	if (headless && imgui_debugger_enabled) {
		imgui_debugger_enabled = false;
		printf("The graphical debugger needs a window; -imgui is ignored in headless mode.\n");
		// Re-state the .dbg policy: it was noted above from a flag that has
		// just been cleared, and without this a headless run would keep loading
		// debug info for a debugger that is not there.
		dbg_load_note_debugger(debugger_enabled || imgui_debugger_enabled);
	}

	if (!headless) {
		// Shows up in the power management area of Linux desktops of applications inhibiting the screensaver
		// As well as the audio mixer
		// Unless hinted, defaults are "My SDL application" and "Playing a game"
#ifdef SDL_HINT_AUDIO_DEVICE_APP_NAME
		SDL_SetHint(SDL_HINT_AUDIO_DEVICE_APP_NAME, "Commander X16 Emulator");
#endif
#ifdef SDL_HINT_APP_NAME
		SDL_SetHint(SDL_HINT_APP_NAME, "Commander X16 Emulator");
#endif
#ifdef SDL_HINT_SCREENSAVER_INHIBIT_ACTIVITY_NAME
		SDL_SetHint(SDL_HINT_SCREENSAVER_INHIBIT_ACTIVITY_NAME, "Emulating modern retro awesomeness");
#endif
		int e = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO | SDL_INIT_TIMER);
		if (e < 0) {
			fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
			exit(-1);
		}
		audio_init(audio_dev_name, audio_buffers);
#ifdef HAS_IMGUI
		// A benchmark that names its panels is a synthetic configuration and
		// must not depend on (or overwrite) the user's imgui.ini. One that
		// does not name them measures the user's own layout, so it loads the
		// ini from the working directory like a normal run.
		if (imgui_debugger_enabled && bench_ui_panels) {
			debug_ui_bench_configure(bench_ui_panels, bench_ui_iotrace, bench_frames != 0);
		}
#endif
		if (!video_init(window_scale, screen_x_scale, scale_quality, render_driver,
		                fullscreen, window_opacity)) {
			audio_close();
			SDL_Quit();
			exit(1);
		}
	}

	wav_recorder_set_path(wav_path);

	memory_init();

	// Here because video_init() can retire the graphical debugger.
	c_frames_host_start(debugger_enabled || imgui_debugger_enabled);
	input_log_host_init();
	keyframes_host_init();

	joystick_init();

	rtc_init(set_system_time);

	machine_reset();

	timing_init();

	if (bench_frames && headless) {
		// Headless never closes a frame (no video_step), so the run would
		// never end -- and it skips audio, so it would not compare anyway.
		fprintf(stderr, "-bench needs a window; it cannot run with -headless.\n");
		exit(1);
	}
	if (capture_cli_frames && headless) {
		fprintf(stderr, "-profile needs a window; it cannot run with -headless.\n");
		exit(1);
	}
	host_prof_init(SDL_GetPerformanceCounter, SDL_GetPerformanceFrequency());
	host_prof_last_cycles = clockticks6502;
	profile_session_init();

	instruction_counter = 0;

#ifdef __EMSCRIPTEN__
	emscripten_cancel_main_loop();
	emscripten_set_main_loop(emscripten_main_loop, 0, 1);
#else
	emulator_loop(NULL);
#endif

	debug_server_shutdown();
	source_view_free();
	dbg_info_free();
	main_shutdown();
	memory_dump_usage_counts();
	return 0;
}

void main_shutdown() {
	if (!headless){
		wav_recorder_shutdown();
		audio_close();
		video_end();
		SDL_Quit();
	}
	if(cartridge_path) {
		// Never under -deterministic, for the same reason as -nvram.
		if (!deterministic_mode && !savestate_any_loaded()) {
			cartridge_save_nvram();
		}
		cartridge_unload();
	}
	files_shutdown();

#ifdef PERFSTAT
	for (int pc = 0xc000; pc < sizeof(stat)/sizeof(*stat); pc++) {
		if (stat[pc] == 0) {
			continue;
		}
		char *label = label_for_address(pc);
		if (!label) {
			continue;
		}
		char *original_label = label;
		uint16_t pc2 = pc;
		if (label[0] == '@') {
			label = NULL;
			while (!label || label[0] == '@') {
				pc2--;
				label = label_for_address(pc2);
			}
		}
		printf("%d\t $%04X %s+%d", stat[pc], pc, label, pc-pc2);
		if (pc-pc2 != 0) {
			printf(" (%s)", original_label);
		}
		printf("\n");
	}
#endif

}

bool
set_kernal_status(uint8_t s)
{
	// There is no KERNAL API to write the STATUS variable.
	// But there is code to read it, READST, which should
	// always look like this:
	// 00:.,d6a0 ad 89 02 lda $0289
	// 00:.,d6a3 0d 89 02 ora $0289
	// 00:.,d6a6 8d 89 02 sta $0289
	// We can extract the location of the STATUS variable
	// from it.

	// JMP in the KERNAL API vectors
	if (debug_read6502(0xffb7, 0, 0) != 0x4c) {
		return false;
	}
	// target of KERNAL API vector JMP
	uint16_t readst = debug_read6502(0xffb8, 0, 0) | debug_read6502(0xffb9, 0, 0) << 8;
	if (readst < 0xc000) {
		return false;
	}
	// ad 89 02 lda $0289
	if (debug_read6502(readst, 0, 0) != 0xad) {
		return false;
	}
	// ad 89 02 lda $0289
	if (debug_read6502(readst + 3, 0, 0) != 0x0d) {
		return false;
	}
	// ad 89 02 lda $0289
	if (debug_read6502(readst + 6, 0, 0) != 0x8d) {
		return false;
	}
	uint16_t status0 = debug_read6502(readst+1, 0, 0) | debug_read6502(readst+2, 0, 0) << 8;
	uint16_t status1 = debug_read6502(readst+4, 0, 0) | debug_read6502(readst+5, 0, 0) << 8;
	uint16_t status2 = debug_read6502(readst+7, 0, 0) | debug_read6502(readst+8, 0, 0) << 8;
	// all three addresses must be the same
	if (status0 != status1 || status0 != status2) {
		return false;
	}

	// everything okay, write the status!
	RAM[status0] = s;
	return true;
}

bool
handle_ieee_intercept()
{
	if (no_ieee_intercept) {
		return false;
	}

	if (regs.pc < 0xFEA8 || (is_gen2 && regs.k != 0) || !is_kernal()) {
		return false;
	}

	if (has_serial) {
		// if we do bit-level serial bus emulation, we don't
		// do high-level KERNAL IEEE API interception
		return false;
	}

	if (sdcard_attached && !prg_file && !using_hostfs) {
		// if should emulate an SD card (and don't need to
		// hack a PRG into RAM), we skip HostFS if it uses unit 8
		return false;
	}

	if (sdcard_attached && prg_file && prg_finished_loading && !using_hostfs) {
		// also skip if we should do SD card and we're done
		// with the PRG hack if HostFS uses unit 8
		return false;
	}

	uint64_t base_ticks = SDL_GetPerformanceCounter();
	// Past the cheap PC checks, so this is reached only for a KERNAL call
	// the emulator may serve itself -- not once per instruction.
	host_prof_begin(HP_HOSTFS);

	static int count_unlistn = 0;
	bool handled = true;
	int s = -1;
	switch(regs.pc) {
		case 0xFEA8: { // EXTAPI16
			if (!regs.is65c816 || (regs.status & 0x20)) { // don't handle if not '816 or if m=1
				handled = false; // punt to kernal's 65C816 check and will break if m=1
				break;
			}
			switch(regs.c) {
				case 5: { // XMACPTR
					s=XMACPTR(regs.status & 0x01);
					if (s == -2) {
						handled = false;
					} else if (s == -3) {
						regs.status |= 1; // SEC (unsupported, or in this case, no open context)
						regs.status &= ~0x30; // REP #$30
					} else {
						regs.status &= ~0x31; // REP #$30 and CLC -> supported
					}
					break;
				}
				case 6: { // XMCIOUT
					s=XMCIOUT(regs.status & 0x01);
					if (s == -2) {
						handled = false;
					} else if (s == -3) {
						regs.status |= 1; // SEC (unsupported, or in this case, no open context)
						regs.status &= ~0x30; // REP #$30
					} else {
						regs.status &= ~0x31; // REP #$30 and CLC -> supported
					}
					break;
				}
				default:
					handled = false;
					break;
			}
			break;
		}
		case 0xFEB1: {
			uint16_t count = regs.a;
			s=MCIOUT(regs.yl << 8 | regs.xl, &count, regs.status & 0x01);
			if (s == -2) {
				handled = false;
			} else if (s == -3) {
				regs.status = (regs.status | 1); // SEC (unsupported, or in this case, no open context)
			} else {
				regs.x = count & 0xff;
				regs.y = count >> 8;
				regs.status &= 0xfe; // clear C -> supported
			}
			break;
		}
		case 0xFF44: {
			uint16_t count = regs.a;
			s=MACPTR(regs.yl << 8 | regs.xl, &count, regs.status & 0x01);
			if (s == -2) {
				handled = false;
			} else if (s == -3) {
				regs.status = (regs.status | 1); // SEC (unsupported, or in this case, no open context)
			} else {
				regs.x = count & 0xff;
				regs.y = count >> 8;
				regs.status &= 0xfe; // clear C -> supported
			}
			break;
		}
		case 0xFF93:
			s=SECOND(regs.a);
			if (s == -2) {
				handled = false;
			}
			break;
		case 0xFF96:
			s=TKSA(regs.a);
			if (s == -2) {
				handled = false;
			}
			break;
		case 0xFFA5:
			s=ACPTR(&regs.a);
			if (s == -2) {
				handled = false;
			} else {
				regs.status = (regs.status & ~3) | (!regs.a << 1); // unconditional CLC, and set zero flag based on byte read
			}
			break;
		case 0xFFA8:
			s=CIOUT(regs.a);
			if (s == -2) {
				handled = false;
			} else {
				regs.status = (regs.status & ~1); // unconditonal CLC
			}
			break;
		case 0xFFAB:
			s=UNTLK();
			if (s == -2) {
				handled = false;
			}
			break;
		case 0xFFAE:
			s=UNLSN();
			if (s == -2) {
				handled = false;
			}
			if (prg_file && sdcard_path_is_set() && ++count_unlistn == 4) {
				// after auto-loading a PRG from the host fs,
				// switch to the SD card if requested
				// 4x UNLISTEN:
				//    2x for LOAD"AUTOBOOT.X16*"
				//    2x for LOAD":*"
				prg_finished_loading = true;
				sdcard_attach();
			}
			break;
		case 0xFFB1:
			s=LISTEN(regs.a);
			if (s == -2) {
				handled = false;
			} else {
				regs.status = (regs.status & ~1); // unconditonal CLC
			}
			break;
		case 0xFFB4:
			s=TALK(regs.a);
			if (s == -2) {
				handled = false;
			} else {
				regs.status = (regs.status & ~1); // unconditonal CLC
			}
			break;
		default:
			handled = false;
			break;
	}

	if (handled) {
		// Served by the host, so it cannot be replayed. Before the clock moves:
		// a replay stops at this instruction and leaves the call to run live.
		if (input_log_is_recording()) {
			input_log_end_unverified("host filesystem call");
		}
		// Add the number CPU cycles equivalent to the amount of time that the operation actually took
		// to prevent the emu from warping after a hostfs load
		if (deterministic_mode) {
			// The host's time is not the machine's: charge nothing, and re-base the
			// pacing so a slow load is not followed by a sprint to catch up.
			timing_init();
		} else {
			uint64_t perf_diff = SDL_GetPerformanceCounter() - base_ticks;
			uint32_t missed_ticks = (uint64_t)(perf_diff * 1000000ULL * MHZ) / SDL_GetPerformanceFrequency();
			clockticks6502 += missed_ticks;
		}
		if (s >= 0) {
			if (!set_kernal_status(s)) {
				printf("Warning: Could not set STATUS!\n");
			}
		}

		increment_wrap_at_page_boundary(&regs.sp);
		uint8_t low = debug_read6502(regs.sp, 0, USE_CURRENT_X16_BANK);
		increment_wrap_at_page_boundary(&regs.sp);
		regs.pc = ((debug_read6502(regs.sp, 0, USE_CURRENT_X16_BANK) << 8) | low) + 1;
	}
	host_prof_end(HP_HOSTFS);
	return handled;
}

void
emscripten_main_loop(void) {
	emulator_loop(NULL);
}

static void
typing_begin(const char *text, bool wait_editor)
{
	typing = text;
	type_wait_editor = wait_editor;
	type_ev_n = type_ev_i = 0;
	type_wait_ready = true;
	type_after_cr = false;
	type_last_at = clockticks6502 - (uint32_t)MHZ * TYPE_LAST_HOLD_US;
	if (warp_pastes) machine_set_warp(true);
}

static void
typing_end(void)
{
	if (typing && warp_pastes) machine_set_warp(warp_held);
	typing = NULL;
	type_ev_n = type_ev_i = 0;
	free(type_buf);
	type_buf = NULL;
}

// x16/type: text typed after anything still being typed.
bool
machine_type(const char *s)
{
	const char *rest = typing ? typing : "";
	char *buf = malloc(strlen(rest) + strlen(s) + 1);
	if (!buf) return false;
	strcpy(buf, rest);
	strcat(buf, s);
	if (typing) {
		free(type_buf);
		type_buf = buf;
		typing = buf;
	} else {
		typing_begin(buf, false);
		type_buf = buf;
	}
	return true;
}

// Bytes not yet typed, counting a key part-way through as one.
size_t
machine_typing_left(void)
{
	if (!typing) return 0;
	return strlen(typing) + (type_ev_i < type_ev_n ? 1 : 0);
}

// One key event at a time: the SMC queue empty and a frame since the last
// event, the main key held before it is let go (longer for the last one).
static void
typing_step(void)
{
	if (!typing || input_log_mode == INPUT_LOG_REPLAYING) return;
	uint32_t since = clockticks6502 - type_last_at;
	if (type_ev_i < type_ev_n) {
		const keytype_event_t *e = &type_ev[type_ev_i];
		const keytype_event_t *prev = type_ev_i ? &type_ev[type_ev_i - 1] : NULL;
		uint32_t wait_us = TYPE_GAP_US;
		if (!e->down && prev && prev->down && prev->code == e->code) {
			wait_us = *typing ? TYPE_HOLD_US : TYPE_LAST_HOLD_US;
		}
		if (i2c_kbd_buffer_count() || since < (uint32_t)MHZ * wait_us) return;
		input_log_set_site(INPUT_SITE_POST);
		i2c_kbd_buffer_add(e->down ? e->code : (e->code | 0x80));
		input_log_set_site(INPUT_SITE_TOP);
		type_last_at = clockticks6502;
		if (++type_ev_i == type_ev_n && type_after_cr) type_wait_ready = true;
		return;
	}
	if (!*typing) {
		typing_end();
		return;
	}
	if (type_wait_ready) {
		// The screen editor blinks the cursor only while it waits for a key.
		if ((type_wait_editor && RAM[BLNSW]) || BRAM[NDX - 0xa000] || i2c_kbd_buffer_count() ||
		    since < (uint32_t)MHZ * TYPE_GAP_US) return;
		type_wait_ready = false;
	}

	uint32_t c;
	int e = 0;
	const char *next;
	if (typing[0] == '\\' && typing[1] == 'X' && typing[2] && typing[3]) {
		uint8_t hi = strtol((char[]){typing[2], 0}, NULL, 16);
		uint8_t lo = strtol((char[]){typing[3], 0}, NULL, 16);
		c = hi << 4 | lo;
		next = typing + 4;
	} else {
		next = utf8_decode((void *)typing, &c, &e);
		c = iso8859_15_from_unicode(c);
	}
	if (!c || e) {
		typing_end();
		return;
	}
	if (c == 0x0A) {
		if (type_after_cr) {
			typing = next;
			type_after_cr = false;
			return;
		}
		c = 0x0D;
	}
	int n = keytype_events(BRAM, (uint8_t)c, type_ev);
	if (!n && c >= 'a' && c <= 'z') n = keytype_events(BRAM, (uint8_t)(c - 0x20), type_ev);
	if (!n) {
		// No key types it in this layout: it can only be pasted.
		if (BRAM[NDX - 0xa000] >= 10) return;
		if (!type_warned) {
			fprintf(stderr, "Typing: no key gives $%02X in this keyboard layout; pasted instead\n", (unsigned)c);
			type_warned = true;
		}
		if (input_log_is_recording()) {
			input_log_note_at(INPUT_SITE_POST, INPUT_EV_PASTE, (uint8_t)c, 0, 0);
		}
		machine_paste_feed((uint8_t)c);
		typing = next;
		type_after_cr = false;
		return;
	}
	type_ev_n = n;
	type_ev_i = 0;
	type_after_cr = (c == 0x0D);
	typing = next;
}


// Per-instruction KERNAL snooping and host-side plumbing: the $ffff
// termination check, the -echo hook, mouse-cursor tracking, PRG auto-load and
// feeding pasted text into the keyboard buffer. Shared by emulator_loop() and
// emulator_step_during_move() so a window drag does not silently skip any of
// it -- notably -echo output, which would otherwise be lost for good.
// Returns false when the caller should stop emulating.
static bool
emulator_post_step(void)
{
	if (regs.pc == 0xffff) {
		if (save_on_exit) {
			machine_dump("CPU program counter reached $ffff");
		}
		return false;
	}

	// Change this comparison value if ever additional KERNAL
	// API calls are snooped in this routine.

	if (regs.pc >= 0xff68 && (!is_gen2 || regs.k == 0) && is_kernal()) {
		if (regs.pc == 0xff68) {
			kernal_mouse_enabled = !!regs.a;
			SDL_ShowCursor((mouse_grabbed || kernal_mouse_enabled) ? SDL_DISABLE : SDL_ENABLE);
		}

		if (echo_mode != ECHO_MODE_NONE && regs.pc == 0xffd2 && input_log_mode != INPUT_LOG_REPLAYING) {
			uint8_t c = regs.a;
			if (echo_mode == ECHO_MODE_COOKED) {
				if (c == 0x0d) {
					printf("\n");
				} else if (c == 0x0a) {
					// skip
				} else if (c < 0x20 || c >= 0x80) {
					printf("\\X%02X", c);
				} else {
					printf("%c", c);
				}
			} else if (echo_mode == ECHO_MODE_ISO) {
				if (c == 0x0d) {
					printf("\n");
				} else if (c == 0x0a) {
					// skip
				} else if (c < 0x20 || (c >= 0x80 && c < 0xa0)) {
					printf("\\X%02X", c);
				} else {
					print_iso8859_15_char(c);
				}
			} else {
				printf("%c", c);
			}
			fflush(stdout);
		}

		if (regs.pc == 0xffcf) {
			// as soon as BASIC starts reading a line...
			static bool prg_done = false;

			if (prg_file && !prg_done) {
				int loadlen = 0;
				// LOAD":*" will cause the IEEE library
				// to load from "prg_file"; a file on the SD card loads by name
				const char *name = prg_card_name[0] ? prg_card_name : ":*";
				int unit = prg_card_name[0] ? 8 : ieee_unit;
				if (prg_override_start >= 0) {
					loadlen = snprintf(paste_text_data, sizeof(paste_text_data), "LOAD\"%s\",%d,1,$%04X\r", name, unit, prg_override_start);
				} else {
					loadlen = snprintf(paste_text_data, sizeof(paste_text_data), "LOAD\"%s\",%d,1\r", name, unit);
				}
				paste_text = paste_text_data;
				prg_done = true;

				if (run_after_load) {
					if (prg_override_start >= 0) {
						snprintf(paste_text_data + loadlen, sizeof(paste_text_data) - loadlen, "SYS$%04X\r", prg_override_start);
					} else {
						snprintf(paste_text_data + loadlen, sizeof(paste_text_data) - loadlen, "RUN\r");
					}
				}
			}
			else if (testbench && !test_init_complete){
				snprintf(paste_text_data, sizeof(paste_text_data), "SYS65533\r");
				paste_text = paste_text_data;
				test_init_complete=true;
			}

			if (paste_text == paste_text_data && !testbench && !paste_start_text) {
				// ...type it on the keyboard
				typing_begin(paste_text, true);
				paste_text = NULL;
			} else if (paste_text) {
				// ...paste BASIC code into the keyboard buffer
				pasting_bas = true;
				if (warp_pastes) machine_set_warp(true);
			}
		}

	}
#if 0 // enable this for slow pasting
	if (!(instruction_counter % 100000))
#endif
	INPUT_LOG_REPLAY(INPUT_SITE_POST);
	while (pasting_bas && input_log_mode != INPUT_LOG_REPLAYING && BRAM[NDX - 0xa000] < 10 &&
	       !(regs.status & 0x04)) {
		uint32_t c;
		int e = 0;

		if (paste_text[0] == '\\' && paste_text[1] == 'X' && paste_text[2] && paste_text[3]) {
			uint8_t hi = strtol((char[]){paste_text[2], 0}, NULL, 16);
			uint8_t lo = strtol((char[]){paste_text[3], 0}, NULL, 16);
			c = hi << 4 | lo;
			paste_text += 4;
		} else {
			paste_text = utf8_decode(paste_text, &c, &e);
			c = iso8859_15_from_unicode(c);
		}
		if (c && !e) {
			if (input_log_is_recording()) {
				input_log_note_at(INPUT_SITE_POST, INPUT_EV_PASTE, (uint8_t)c, 0, 0);
			}
			machine_paste_feed((uint8_t)c);
		} else {
			pasting_bas = false;
			if (warp_pastes) machine_set_warp(warp_held);
			paste_text = NULL;
			if (clipboard_buffer) {
				SDL_free(clipboard_buffer);
				clipboard_buffer = NULL;
			}
		}
	}
	typing_step();

	return true;
}

// Set when emulator_post_step() reports that emulation should stop (the guest
// reached $ffff). The drag loop cannot exit the program from inside the OS
// modal loop, so it latches this and stops stepping; emulator_loop() unwinds
// once the drag is over.
static bool emulator_stop_requested = false;

// Longest we will spend emulating inside a single timer tick. The OS cannot
// deliver mouse input to the drag while we are in the window procedure, so a
// long slice is felt directly as a jerky window. A frame that does not finish
// in time simply continues on the next tick.
#define MOVE_SLICE_BUDGET_MS 6

// Record the instruction about to execute into the disassembly code map. Call
// immediately before step6502() at every execution site so coverage of real
// instruction starts (and the M/X/E flag state that fixes 65C816 operand
// widths) is complete. The emulation-mode width bits are folded into the stored
// status so it can be fed straight into disasm()'s implied_status.
static inline void
code_map_record_current(void)
{
	uint8_t status = regs.status;
	// step6502() forces 8-bit memory/index widths whenever the emulation flag
	// is set (true for the 65C02 always, and the 65C816 in emulation mode), so
	// mirror that here — otherwise a record taken just after a PLP/RTI that
	// pulled the width bits clear would disassemble past addresses too wide.
	if (regs.e)
		status |= (uint8_t)(FLAG_INDEX_WIDTH | FLAG_MEMORY_WIDTH);
	code_map_record(regs.pc, regs.k, memory_get_ram_bank(), memory_get_rom_bank(), status);
}

// Keep the budget module in step with the machine. The video mode can change
// under the guest (VGA and NTSC have different frame periods) and -mhz sets the
// clock, so the frame period is recomputed rather than latched once at startup.
//
// The budget deliberately follows the machine's NATIVE clock, not
// timing_get_speed_khz(): the speed control exists so a routine can be watched
// at 25 kHz, and a budget that shrank to match would report every frame as a
// catastrophic overrun for a machine that is running perfectly well.
static inline void
perf_budget_sync_machine(void)
{
	// PIXEL_FREQ is 25 MHz, so cycles = mhz * dot_clocks / 25.
	const uint32_t dots = video_frame_dot_clocks();
	perf_budget_configure((uint32_t)MHZ * 1000u,
	                      (uint32_t)(((uint64_t)MHZ * dots) / 25u),
	                      video_frame_scanlines());

	// The bandwidth model needs the same scanline count, and nothing else: its
	// per-line window is VERA's own 800 clocks, which no emulator setting can
	// move.
	vera_bandwidth_configure(video_frame_scanlines());
}

// Record one executed instruction against the performance budget. `pc`/`pbank`
// are the instruction that just RAN -- regs.pc has already moved on to the next
// one by the time this is called.
//
// The enabled test is here rather than only inside perf_budget_step() because
// arguments are evaluated before the callee can decline them: cpu_irq_depth()
// is a real call, and leaving it to be made on every instruction of every run
// would be the whole cost of profiling paid by machines that are not profiling.
static inline void
perf_budget_record(uint32_t clocks, uint16_t pc, uint8_t pbank)
{
	if (!perf_budget_enabled)
		return;
	perf_budget_step(clocks, pc, pbank, waiting != 0, cpu_irq_depth());
}

// Close a frame, charging it the host time that emulating and drawing it took.
// Called before timing_update(), so the throttle's sleep is excluded: what a
// perf panel wants to know is how long the work took, not how long we then
// waited around to stay in sync.
static inline void
perf_budget_close_frame(void)
{
	static uint64_t mark = 0;
	uint32_t        host_us = 0;
	const uint64_t  now  = SDL_GetPerformanceCounter();
	const uint64_t  freq = SDL_GetPerformanceFrequency();
	if (mark && freq)
		host_us = (uint32_t)(((now - mark) * 1000000ULL) / freq);
	mark = now;

	perf_budget_sync_machine();
	perf_budget_frame_end(host_us);
}

// Advance the emulator from inside the OS modal window move/resize loop (see
// video_win32.c). That loop blocks emulator_loop() entirely, so without this
// the machine would freeze while the window is dragged.
//
// Two things matter for the drag to stay smooth: never sleep here, and never
// run for long. We pace by checking how far ahead of the wall clock we are and
// skipping the tick if we are ahead, rather than sleeping the deficit away, and
// we cap how much emulation one tick may do. Shares cpu_step_base and the
// timing accumulators with emulator_loop(), so emulation resumes seamlessly
// when the drag ends.
// Whether the graphical debugger or a DAP server needs the status check. Both
// were out-of-line calls in the per-instruction gate; neither changes faster
// than a frame (the debugger window opening or failing, the server starting),
// so they are read once per emulated frame instead.
static bool debug_gate_ui;
static bool debug_gate_dap;

static void
debug_gate_refresh(void)
{
	debug_gate_ui  = imgui_debugger_enabled && video_debug_ui_available();
	debug_gate_dap = debug_server_is_enabled();
}

// Close the host-time frame with the guest cycles it covered.
static void
host_prof_close_frame(void)
{
	const uint32_t now    = clockticks6502;
	const uint32_t cycles = now - host_prof_last_cycles;
	// A spike is a frame that took longer to emulate than it takes to show:
	// its own guest cycles at the machine's clock, 16.8 ms for a VGA frame at
	// 8 MHz. Set per frame, so a non-VGA mode or another clock needs no case.
	host_prof_set_spike_us(MHZ ? cycles / MHZ : 0);
	host_prof_frame_end(cycles);
	host_prof_last_cycles = now;
}

static void
bench_report(void)
{
	host_prof_summary_t s;
	host_prof_summary(&s);

	printf("\n=== host profile: %u frames, %.2f s wall%s%s ===\n", s.frames, s.wall_s,
	       warp_mode ? ", warp" : "", imgui_debugger_enabled ? ", -imgui" : "");
	printf("emulated %.2f MHz, %.1f frames/s, debugger UI %.1f Hz (%u UI frames)\n",
	       s.emu_mhz, s.fps, s.ui_hz, s.ui_frames);
	printf("busy per frame (wall - sleep): p50 %u us, p95 %u us, max %u us over %d frames\n",
	       s.busy_p50_us, s.busy_p95_us, s.busy_max_us, s.busy_samples);
	printf("%-10s %12s %14s\n", "section", "ms per s", "us per frame");
	for (int i = 0; i < HP_SECTIONS; i++) {
		printf("%-10s %12.2f %14.1f\n", host_prof_section_name((hp_section_t)i),
		       s.ms_per_s[i], s.us_per_frame[i]);
	}
	const int np = host_prof_panel_count();
	if (np > 0) {
		printf("%-14s %8s %10s %10s %10s\n", "panel", "renders", "avg us", "max us", "ms per s");
		for (int i = 0; i < np; i++) {
			host_prof_panel_t p;
			if (host_prof_panel_get(i, &p) && p.calls) {
				printf("%-14s %8u %10.1f %10u %10.2f\n", p.name, p.calls, p.avg_us, p.max_us,
				       p.ms_per_s);
			}
		}
	}
	printf("recorders: perf_budget %s (%d frames in ring), vera_bandwidth %s, "
	       "io_trace %s (%d/%d events)\n",
	       perf_budget_is_enabled() ? "on" : "off", perf_budget_frame_count(),
	       vera_bandwidth_is_enabled() ? "on" : "off", io_trace_enabled ? "on" : "off",
	       io_trace_count(), io_trace_capacity());
	// Where the guest ended up: a run whose program never got past its start
	// menu still produces a perfectly plausible profile -- of the menu's wait.
	printf("guest PC at end: %02X:%04X (RAM bank %u, ROM bank %u)%s\n", (unsigned)regs.k,
	       (unsigned)regs.pc, (unsigned)memory_get_ram_bank(), (unsigned)memory_get_rom_bank(),
	       waiting ? ", in WAI" : "");

	// Spikes: frames that could not have kept real speed, and where their
	// time went.
	printf("spikes (busy > frame period, %u us): %u of %u frames", host_prof_spike_us(),
	       host_prof_spikes(), s.frames);
	if (host_prof_spikes()) {
		printf("; dominated by");
		for (int i = 0; i < HP_SECTIONS; i++) {
			const uint32_t n = host_prof_spikes_by((hp_section_t)i);
			if (n)
				printf(" %s %u", host_prof_section_name((hp_section_t)i), n);
		}
	}
	printf("\n");

	host_prof_frame_t w[HP_WORST_FRAMES];
	const int nw = host_prof_worst(w, HP_WORST_FRAMES);
	if (nw > 0) {
		printf("worst frames by busy time (us):\n%-7s %7s %7s", "frame", "busy", "wall");
		for (int i = 0; i < HP_SECTIONS; i++)
			printf(" %8s", host_prof_section_name((hp_section_t)i));
		printf(" %3s  %s\n", "ui", "dominant");
		for (int k = 0; k < nw; k++) {
			printf("%-7u %7u %7u", w[k].frame, w[k].busy_us, w[k].wall_us);
			for (int i = 0; i < HP_SECTIONS; i++)
				printf(" %8u", w[k].us[i]);
			printf(" %3u  %s\n", w[k].ui_frames,
			       host_prof_section_name(host_prof_dominant(&w[k])));
		}
	}
	fflush(stdout);
}

// Called once per closed host frame. Returns false when -bench is finished.
static bool
bench_tick(void)
{
	static uint32_t n = 0;
	static bool     measuring = false;
	if (!bench_frames) {
		return true;
	}
	n++;
	if (!measuring) {
		if (n >= bench_warmup) {
			host_prof_reset();
			measuring = true;
			n = 0;
		}
		return true;
	}
	if (n >= bench_frames) {
		bench_report();
		return false;
	}
	return true;
}

static void
is_joy_set(int slot, uint16_t mask)
{
	joystick_set_virtual(slot, mask);
}

static void
is_joy_off(int slot)
{
	joystick_clear_virtual(slot);
}

static void
is_key(int sc, bool down)
{
	handle_keyboard(down, SDL_GetKeyFromScancode((SDL_Scancode)sc), (SDL_Scancode)sc);
}

// Called once per closed frame: delivers the input script's events for the
// frame just completed (frame 1 is the first).
static void
input_tick(void)
{
	static uint32_t         frame = 0;
	static const is_hooks_t hooks = {is_joy_set, is_joy_off, is_key};
	if (input_script_loaded) {
		input_script_frame(++frame, &hooks);
	}
}

// Called once per closed frame, after profile_session_frame_end(). Returns
// false when -profile is finished.
static bool
capture_cli_tick(void)
{
	static uint32_t n       = 0;
	static bool     started = false;
	if (!capture_cli_frames) {
		return true;
	}
	if (!started) {
		if (++n >= capture_cli_warmup) {
			cap_config_t c = {0};
			c.frames       = capture_cli_frames;
			c.recorders    = capture_cli_recorders;
			if (!cap_start(&c)) {
				fprintf(stderr, "-profile: the recorders could not be armed.\n");
				return false;
			}
			started = true;
		}
		return true;
	}
	if (cap_state() == CAP_DONE) {
		profile_session_print(stdout, 40);
		if (profile_out) {
			char path[PATH_MAX];
			snprintf(path, sizeof path, "%s.folded", profile_out);
			const int folded = profile_session_export_folded(path);
			printf("%s: %d call paths\n", path, folded);
			snprintf(path, sizeof path, "%s.json", profile_out);
			const int json = profile_session_export_json(path);
			printf("%s: %d records\n", path, json);
			if (profile_session_has_waterfall()) {
				snprintf(path, sizeof path, "%s.trace.json", profile_out);
				const int trace = profile_session_export_trace(path);
				printf("%s: %d trace events\n", path, trace);
			}
		}
		bench_report(); // the host's side of the same frames
		return false;
	}
	return true;
}

void
emulator_step_during_move(void)
{
	if (headless || emulator_stop_requested) {
		return;
	}
	// Presenting can dispatch messages, which can land back here. Emulating
	// re-entrantly would corrupt the clock accounting.
	static bool in_step = false;
	if (in_step) {
		return;
	}
	// A DAP server keeps running too. The no-pump status path below never
	// reads the socket, so requests wait for the drag to end; what the machine
	// itself announces meanwhile (a stop, a finished step) is still sent, but
	// with no-wait set so a client that is not reading costs it at once rather
	// than stalling the window procedure for the send loop's 500 ms.

	// Already ahead of real time: do nothing at all. This is the common case
	// now that a fast drag calls us on every mouse message, and it has to stay
	// cheap -- no emulation, and no present either.
	if (!warp_mode && !input_log_seeking && timing_lead_us() > 0) {
		return;
	}

	in_step = true;
	debug_server_set_no_wait(true);

	bool new_frame = false;
	bool ran_instruction = false;
	uint32_t steps = 0;
	const uint32_t slice_start = SDL_GetTicks();
	do {
		// Preserve the normal loop's breakpoint, watchpoint, interrupt and step
		// transitions without entering a debugger SDL event pump from this
		// nested window procedure. Check before the first instruction and every
		// one after it, so a breakpointed instruction is never executed.
		STATE_SLOTS_POLL();
		INPUT_LOG_REPLAY(INPUT_SITE_TOP);
		if ((debugger_enabled || debug_gate_ui)
		    && DEBUGPollStatusNoPump(regs.pc) != 0) {
			break;
		}
		if (handle_ieee_intercept()) {
			// Polled here too: this loop can run many intercepts without ever
			// returning to the main loop, and only one completed load is held
			// at a time, so a second would overwrite the first. Reachable only
			// via -dbgauto; the status check repeats before the next instruction.
			host_prof_begin(HP_DBGINFO);
			dbg_load_poll();
			host_prof_end(HP_DBGINFO);
			continue;
		}
		instruction_counter += waiting ^ 0x1;
		const uint16_t perf_pc    = regs.pc;
		const uint8_t  perf_pbank = regs.k;
		uint8_t ph_op = 0, ph_ram = 0, ph_rom = 0;
		if (perf_hist_enabled) {
			ph_ram = memory_get_ram_bank();
			ph_rom = memory_get_rom_bank();
			if (perf_hist_in_caller(perf_pc))
				ph_op = debug_read6502(perf_pc, 0, USE_CURRENT_X16_BANK);
		}
		if ((debugger_enabled || imgui_debugger_enabled) && !waiting) {
			code_map_record_current();
		}
		step6502();
		ran_instruction = true;
		uint32_t clocks = clockticks6502 - cpu_step_base;
		cpu_step_base = clockticks6502;
		perf_budget_record(clocks, perf_pc, perf_pbank);
		if (perf_hist_enabled)
			perf_hist_step_(clocks, perf_pc, ph_ram, ph_rom, ph_op, regs.pc, cpu_irq_depth() > 0);
		const bool via1_line = via1_irq_line(clocks);
		const bool vera_line = video_irq_line(clocks);
		via1_step(clocks);
		vera_spi_step(MHZ, clocks);
		if (has_serial) {
			serial_step(clocks);
			via1_pb6_update();
		}
		if (has_via2) {
			via2_step(clocks);
		}
		new_frame |= video_step_rest(MHZ, clocks);
		for (uint32_t i = 0; i < clocks; i++) {
			i2c_step();
		}
		rtc_step(clocks);
		audio_step_rest(clocks);
		midi_serial_step(clocks);
		if (ym2151_irq_support) {
			audio_render();
		}
		if (vera_line || via1_line || (has_via2 && via2_irq()) || (ym2151_irq_support && YM_irq()) || (has_midi_card && midi_serial_irq())) {
			irq6502();
		}
		if (!emulator_post_step()) {
			emulator_stop_requested = true;
			break;
		}
		// Reading the clock every instruction would cost more than it saves.
		if ((++steps & 0x3FF) == 0 && SDL_GetTicks() - slice_start >= MOVE_SLICE_BUDGET_MS) {
			break;
		}
	} while (!new_frame && steps < 4000000);

	// Only worth presenting once the frame is actually finished; a partial
	// frame looks no different from the one already on screen.
	if (new_frame) {
		video_present_no_input();
		perf_budget_close_frame();
		perf_hist_close_frame();
	}
	if (ran_instruction) {
		timing_update_no_sleep();
	}
	if (new_frame) {
		host_prof_close_frame();
		profile_session_frame_end();
		debug_gate_refresh();
		input_log_tick();
		input_log_set_site(INPUT_SITE_FRAME);
		INPUT_LOG_REPLAY(INPUT_SITE_FRAME);
		input_tick();
		input_log_set_site(INPUT_SITE_TOP);
		debug_server_frame_end();
		state_slots_frame_end();
	}

	debug_server_set_no_wait(false);
	in_step = false;
}

void *
emulator_loop(void *param)
{
	cpu_step_base = clockticks6502;
	debug_gate_refresh();
	for (;;) {
		// A drag may have run the guest to $ffff while the OS held us in its
		// modal loop; finish unwinding now that we are back in control.
		if (emulator_stop_requested) break;

		if (smc_requested_reset) machine_reset();

		if (testbench && regs.pc == 0xfffd){
			testbench_init();
		}

		// The graphical debugger needs this too: DEBUGGetCurrentStatus() is what
		// detects breakpoint arrival and completes a step, and it delegates the
		// pause loop to whichever UI is up. Tested against the window rather
		// than the flag alone, so that no path can park the machine in a pause
		// loop that has no UI to resume it.
		//
		// The guest can clear debugger_enabled by writing $9FB0. With a DAP
		// client attached that must not take the debugger down with it: nothing
		// would poll the socket again, breakpoints would stop being tested, and
		// the client would hang with no way back. Running the status hook here
		// rather than polling separately also keeps the socket work behind the
		// 1-in-1000 throttle inside it -- a bare poll in this loop is one
		// syscall per emulated instruction.
		//
		// The gate reads cached answers (debug_gate_refresh()), and
		// DEBUGPollStatus() skips the full check while nothing can stop the
		// machine: both used to be out-of-line calls on every instruction,
		// which was the largest single host cost of having a debugger
		// attached at all.
		// A quick save or load waits for the first instruction of a frame:
		// here, before the debugger's poll, which is where an x16/step stops.
		STATE_SLOTS_POLL();
		if (debugger_enabled || debug_gate_ui || debug_gate_dap) {
			INPUT_LOG_REPLAY(INPUT_SITE_TOP);
			int dbgCmd = DEBUGPollStatus(regs.pc);
			if (dbgCmd > 0) continue;
			if (dbgCmd < 0) break;
		}

#ifdef PERFSTAT

//		if (memory_get_rom_bank() == 3) {
//			stat[pc]++;
//		}
		if (memory_get_rom_bank() == 3) {
			static uint8_t old_sp;
			static uint16_t base_pc;
			if (regs.sp < old_sp) {
				base_pc = pc;
			}
			old_sp = regs.sp;
			stat[base_pc]++;
		}
#endif

#ifdef TRACE
		if (regs.pc == trace_address && trace_address != 0) {
			trace_mode = true;
		}
		if (trace_mode && !waiting) {
			char *lst = lst_for_address(regs.pc);
			if (lst) {
				char *lf;
				while ((lf = strchr(lst, '\n'))) {
					for (int i = 0; i < 120; i++) {
						printf(" ");
					}
					if (regs.is65c816) {
						printf("        "); // 8 extra width
					}
					for (char *c = lst; c < lf; c++) {
						printf("%c", *c);
					}
					printf("\n");
					lst = lf + 1;
				}
			}

			printf("[%8d] ", instruction_counter);

			int32_t eff_addr;

			char *label = label_for_address(regs.pc);
			int label_len = label ? strlen(label) : 0;
			if (label) {
				printf("%s", label);
			}
			for (int i = 0; i < 20 - label_len; i++) {
				printf(" ");
			}

			if (regs.pc >= 0xc000 && regs.k == 0) {
				printf (" %02x", memory_get_rom_bank());
			} else if (regs.pc >= 0xa000 && regs.k == 0) {
				printf (" %02x", memory_get_ram_bank());
			} else {
				printf (" --");
			}

			printf(":.,%04x ", regs.pc);

			char disasm_line[15];
			int len = disasm(regs.pc, regs.k, RAM, disasm_line, sizeof(disasm_line), -1, regs.status, &eff_addr);
			for (int i = 0; i < len; i++) {
				printf("%02x ", debug_read6502(regs.pc + i, regs.k, USE_CURRENT_X16_BANK));
			}
			for (int i = 0; i < 9 - 3 * len; i++) {
				printf(" ");
			}
			printf("%s", disasm_line);
			for (int i = 0; i < 15 - strlen(disasm_line); i++) {
				printf(" ");
			}
			if (regs.is65c816) {
				printf("C=$%04x X=$%04x Y=$%04x S=$%04x P=", regs.c, regs.x, regs.y, regs.sp);
				for (int i = 7; i >= 0; i--) {
					printf("%c", (regs.status & (1 << i)) ? "czidxmvn"[i] : '-');
				}

				putchar(regs.e ? 'e' : '-');
			} else {
				printf("A=$%02x X=$%02x Y=$%02x S=$%02x P=", regs.a, regs.xl, regs.yl, regs.sp & 0xff);
				for (int i = 7; i >= 0; i--) {
					printf("%c", (regs.status & (1 << i)) ? "czidb-vn"[i] : '-');
				}
			}

			if (eff_addr == 0x9f23 && regs.k == 0) {
				printf(" VRAM=$%05x ", video_get_address(0));
			} else if (eff_addr == 0x9f24 && regs.k == 0) {
				printf(" VRAM=$%05x ", video_get_address(1));
			} else if (eff_addr >= 0xc000 && regs.k == 0) {
				printf(" EA=$%02x:%04x ", memory_get_rom_bank(), eff_addr);
			} else if (eff_addr >= 0xa000 && regs.k == 0) {
				printf(" EA=$%02x:%04x ", memory_get_ram_bank(), eff_addr);
			} else if (eff_addr >= 0) {
				printf(" EA=$--:%04x ", eff_addr);
			} else {
				printf("             ");
			}

			if (lst) {
				printf("%s      %s", regs.is65c816 ? "" : " ", lst);
			}

			printf("\n");
		}
#endif

		if (handle_ieee_intercept()) {
			// The only place a load can complete, so the only place worth
			// looking. Polling here rather than once per instruction also
			// makes the single pending slot self-evidently safe: an intercept
			// finishes at most one channel, and it is drained before the next
			// one can run.
			host_prof_begin(HP_DBGINFO);
			dbg_load_poll();
			host_prof_end(HP_DBGINFO);
			continue;
		}

		instruction_counter += waiting ^ 0x1;

		// The code map is what the disassembly views anchor on: without it every
		// line above the PC is decoded from a mid-instruction byte. The ImGui
		// Disassembly panel is built entirely on it, so it has to be recorded
		// for -imgui too, not just -debug.
		if ((debugger_enabled || imgui_debugger_enabled) && !waiting) {
			code_map_record_current();
		}
		const uint16_t perf_pc    = regs.pc;
		const uint8_t  perf_pbank = regs.k;
		uint8_t ph_op = 0, ph_ram = 0, ph_rom = 0;
		if (perf_hist_enabled) {
			ph_ram = memory_get_ram_bank();
			ph_rom = memory_get_rom_bank();
			if (perf_hist_in_caller(perf_pc))
				ph_op = debug_read6502(perf_pc, 0, USE_CURRENT_X16_BANK);
		}
		step6502();
		uint32_t clocks = clockticks6502 - cpu_step_base;
		cpu_step_base = clockticks6502;
		perf_budget_record(clocks, perf_pc, perf_pbank);
		if (perf_hist_enabled)
			perf_hist_step_(clocks, perf_pc, ph_ram, ph_rom, ph_op, regs.pc, cpu_irq_depth() > 0);
		bool new_frame = false;
		const bool via1_line = via1_irq_line(clocks);
		const bool vera_line = video_irq_line(clocks);
		via1_step(clocks);
		vera_spi_step(MHZ, clocks);
		if (has_serial) {
			serial_step(clocks);
			via1_pb6_update();
		}
		if (has_via2) {
			via2_step(clocks);
		}
		if (!headless) {
			new_frame |= video_step_rest(MHZ, clocks);
		}

		for (uint32_t i = 0; i < clocks; i++) {
			i2c_step();
		}
		rtc_step(clocks);

		if (!headless) {
			audio_step_rest(clocks);
		}

		midi_serial_step(clocks);

		if (!headless && new_frame) {
			// Never under -deterministic: instances sharing a path would race.
			if (nvram_dirty && nvram_path && !deterministic_mode && !savestate_any_loaded() &&
			    input_log_mode != INPUT_LOG_REPLAYING) {
				SDL_RWops *f = SDL_RWFromFile(nvram_path, "wb");
				if (f) {
					SDL_RWwrite(f, nvram, 1, sizeof(nvram));
					SDL_RWclose(f);
				}
				nvram_dirty = false;
			}

			input_log_tick();
			input_log_set_site(INPUT_SITE_FRAME);
			INPUT_LOG_REPLAY(INPUT_SITE_FRAME);
			host_prof_begin(HP_EVENTS);
			const bool keep_going = video_update();
			host_prof_end(HP_EVENTS);
			if (!keep_going) {
				break;
			}

			// Before timing_update(), which sleeps off whatever surplus the
			// frame left: the budget wants the cost of the work, not the wait.
			perf_budget_close_frame();
			perf_hist_close_frame();

			timing_update();

			// After it, unlike the guest budget: the host frame is the whole
			// interval, sleep included, so its sections sum to wall time.
			host_prof_close_frame();
			profile_session_frame_end();
			debug_gate_refresh();
			input_tick();
			input_log_set_site(INPUT_SITE_TOP);
			debug_server_frame_end();
			state_slots_frame_end();
			if (!bench_tick() || !capture_cli_tick()) {
				break;
			}
#ifdef __EMSCRIPTEN__
			// After completing a frame we yield back control to the browser to stay responsive
			return 0;
#endif
		}

		// The optimization from the opportunistic batching of audio rendering
		// is lost if we need to track the YM2151 IRQ, so it has been made a
		// command-line switch that's disabled by default.
		if (ym2151_irq_support) {
			audio_render();
		}

		if (vera_line || via1_line || (has_via2 && via2_irq()) || (ym2151_irq_support && YM_irq()) || (has_midi_card && midi_serial_irq())) {
//			printf("IRQ!\n");
			irq6502();
		}

		if (!emulator_post_step()) {
			break;
		}
	}

	return 0;
}

// ─── Save states ─────────────────────────────────────────────────────────────
//
// cpu_step_base is machine state, not bookkeeping: an interrupt taken at
// the end of a loop pass charges its entry cycles to the CPU clock after the
// devices were stepped, and the next pass hands exactly that difference to
// VIA, VERA, the sound chips and the rest. Restoring the clock without it
// would give the devices a different number of cycles than the CPU spent.

void
main_state_save(ss_writer *w)
{
	ss_begin(w, "MAIN", 1);
	ss_put_u32(w, cpu_step_base);
	ss_put_u32(w, (uint32_t)instruction_counter);
	ss_end(w);
}

void
main_state_load(ss_reader *r)
{
	ss_open(r, "MAIN");
	cpu_step_base  = ss_get_u32(r);
	instruction_counter = (int)ss_get_u32(r);
	ss_close(r);
}

// After a load: host-side things that measured the old timeline start again,
// and text still waiting to be typed is dropped. It was meant for the machine
// that was replaced, and a load is a clean starting point.
void
main_state_loaded(void)
{
	host_prof_last_cycles = clockticks6502;
	c_frames_clear();
	if (pasting_bas) {
		pasting_bas = false;
		if (warp_pastes) machine_set_warp(warp_held);
	}
	paste_text = NULL;
	typing_end();
	if (clipboard_buffer) {
		SDL_free(clipboard_buffer);
		clipboard_buffer = NULL;
	}
}
