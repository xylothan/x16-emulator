// The key codes the SMC queues for a key's press and release.
//
// ORACLE: x16-smc ps2.h: E0 7C (Print Screen) is keycode 124; Pause's make
// sequence queues 126 and it has no break. hwtest HW7E $E7, $E8.

#include "support/harness.h"

#include <SDL.h>
#include <stdbool.h>
#include <stdint.h>

#include "keyboard.h"

bool log_keyboard = false;

static uint8_t queued[8];
static int     nqueued;

void
i2c_kbd_buffer_add(uint8_t value)
{
	if (nqueued < (int)sizeof queued) queued[nqueued++] = value;
}

static void
press_and_release(SDL_Scancode sc)
{
	nqueued = 0;
	handle_keyboard(true, SDLK_UNKNOWN, sc);
	handle_keyboard(false, SDLK_UNKNOWN, sc);
}

static void
test_print_screen(void)
{
	press_and_release(SDL_SCANCODE_PRINTSCREEN);
	check_eq(nqueued, 2, "a make and a break");
	check_eq(queued[0], 124, "make 124");
	check_eq(queued[1], 124 | 0x80, "break 252");
}

static void
test_pause_has_no_break(void)
{
	press_and_release(SDL_SCANCODE_PAUSE);
	check_eq(nqueued, 1, "a make only");
	check_eq(queued[0], 126, "make 126");
}

static void
test_a_key_has_both(void)
{
	press_and_release(SDL_SCANCODE_A);
	check_eq(nqueued, 2, "a make and a break");
	check_eq(queued[0], 31, "make 31");
	check_eq(queued[1], 31 | 0x80, "break 159");
}

int
main(void)
{
	test_print_screen();
	test_pause_has_no_break();
	test_a_key_has_both();
	return x16_test_summary("keyboard_codes");
}
