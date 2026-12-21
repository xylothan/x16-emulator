// The output mix against the X16's line out.
// Oracle: hwtest HW9 recorded from line out; levels against a PSG pulse at
// volume 63, per channel.

#include "../src/audio.c"

#include "support/harness.h"

#include <math.h>

uint8_t MHZ = 8;
bool    input_log_seeking = false;

void YM_Create(int clock) { (void)clock; }
void YM_init(int sample_rate, int frame_rate) { (void)sample_rate; (void)frame_rate; }
void YM_stream_update(uint16_t *output, uint16_t *host_output, uint32_t numsamples)
{
	(void)output; (void)host_output; (void)numsamples;
}
void YM_sync(uint8_t cycle) { (void)cycle; }
uint8_t YM_debug_get_effective_mute_mask(void) { return 0; }
void psg_render_split(int16_t *buf, int16_t *host_buf, unsigned num_samples)
{
	(void)buf; (void)host_buf; (void)num_samples;
}
uint16_t psg_debug_get_effective_mute_mask(void) { return 0; }
void pcm_render(int16_t *buf, unsigned num_samples) { (void)buf; (void)num_samples; }
void midi_synth_render(int16_t *buf, int len) { (void)buf; (void)len; }
void wav_recorder_process(const int16_t *samples, const int num_samples) { (void)samples; (void)num_samples; }

static void
fill(int16_t *buf, int16_t v)
{
	for (int i = 0; i < 2 * SAMPLES_PER_BUFFER; i++) {
		buf[i] = v;
	}
}

// Every source at v (or 0), mixed once.
static int32_t
mix(int16_t psg, int16_t pcm, int16_t ym, int16_t fs)
{
	audio_set_deterministic(true);
	audio_init("none", 8);
	fill(psg_buf, psg);
	fill(pcm_buf, pcm);
	fill(ym_buf, ym);
	fill(fs_buf, fs);
	int32_t l, r;
	mix_at_read_pos(psg_buf, ym_buf, &l, &r);
	check_eq((uint32_t)l, (uint32_t)r, "both channels alike");
	return l;
}

// HW9 PCM volume 14 and 15 follow VERA's volume table with no compression.
static void
test_full_scale_pcm_fits_the_output(void)
{
	check_eq((uint32_t)mix(0, 32767, 0, 0), 32767, "full-scale PCM is the output's full scale");
	check_eq((uint32_t)-mix(0, -32768, 0, 0), 32768, "negative full scale too");
	check_eq((uint32_t)mix(16384, 0, 0, 0), 16384, "PSG at the same scale as PCM");
}

// HW9 ym sine, ym fm, ym noise, TL 8..32, kc $2A/$6A: 3.5-3.9 dB below the
// developer board's mix against PSG.
static void
test_ym_level_against_vera(void)
{
	const int32_t vera = mix(16384, 0, 0, 0);
	const int32_t ym   = mix(0, 0, 16384, 0);
	const double  db   = 20 * log10((double)ym / vera / 0.5);
	check(db > -3.8 && db < -3.5, "YM 3.65 dB below half of VERA's level");
}

static void
test_midi_synth_twice_vera(void)
{
	check_eq((uint32_t)mix(0, 0, 0, 8192), 2 * (uint32_t)mix(8192, 0, 0, 0), "MIDI synth at twice VERA");
}

int
main(void)
{
	test_full_scale_pcm_fits_the_output();
	test_ym_level_against_vera();
	test_midi_synth_twice_vera();
	audio_close();
	return x16_test_summary("audio_mix");
}
