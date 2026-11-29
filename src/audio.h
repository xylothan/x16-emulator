// Commander X16 Emulator
// Copyright (c) 2020 Frank van den Hoef
// All rights reserved. License: 2-clause BSD

#pragma once

#include <SDL.h>
#include <stdbool.h>

#define AUDIO_SAMPLERATE (25000000 / 512)

void audio_init(const char *dev_name, int num_audio_buffers);
void audio_close(void);
// Clock the sound chips at a fixed rate whether or not a device opens (and with
// -sound none). Call before audio_init().
void audio_set_deterministic(bool on);
// Whether the sound chips are being clocked at all. With no device and no
// -deterministic they are not, so their phases and levels stand still.
bool audio_is_running(void);
void audio_step(int cpu_clocks);
// Step the sound chips up to the access OFFSET cycles into the current
// instruction.
void audio_catch_up(unsigned offset);
// After the instruction: step the CLOCKS cycles it took, less any already
// caught up.
void audio_step_rest(unsigned clocks);
void audio_render();
// After audio_render(): VERA clocks (1-512) since VERA's last render, or 0
// when the sound chips are not running.
unsigned audio_vera_clocks(void);
// Without audio_render(): the same while VERA is rendered up to now, else 512,
// after the last render's fetch.
unsigned audio_vera_read_clocks(void);

void audio_usage(void);
