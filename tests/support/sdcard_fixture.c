// Link seam for testing the real sdcard.c.
//
// The card image is a buffer in memory. Tracing and input logging are inert.

#include "files.h"
#include "input_log.h"
#include "io_trace.h"
#include "sdcard_fixture.h"

#include <stdlib.h>
#include <string.h>

// ─── The image ──────────────────────────────────────────────────────────────

uint8_t  sdcard_fixture_image[SDCARD_FIXTURE_SIZE];
uint32_t sdcard_fixture_writes;

struct x16file {
	int64_t pos;
};

static struct x16file image_file;

struct x16file *
x16open(const char *path, const char *attribs)
{
	(void)path;
	(void)attribs;
	image_file.pos = 0;
	return &image_file;
}

void x16close(struct x16file *f) { (void)f; }

int64_t x16size(struct x16file *f) { (void)f; return SDCARD_FIXTURE_SIZE; }

int64_t x16tell(struct x16file *f) { return f->pos; }

int
x16seek(struct x16file *f, int64_t pos, int origin)
{
	if (origin == XSEEK_CUR) pos += f->pos;
	if (origin == XSEEK_END) pos += SDCARD_FIXTURE_SIZE;
	if (pos < 0 || pos > SDCARD_FIXTURE_SIZE) return -1;
	f->pos = pos;
	return (int)pos;
}

uint64_t
x16read(struct x16file *f, uint8_t *data, uint64_t data_size, uint64_t data_count)
{
	uint64_t n = 0;
	while (n < data_count && f->pos + (int64_t)data_size <= SDCARD_FIXTURE_SIZE) {
		memcpy(data + n * data_size, sdcard_fixture_image + f->pos, (size_t)data_size);
		f->pos += (int64_t)data_size;
		n++;
	}
	return n;
}

uint64_t
x16write(struct x16file *f, const uint8_t *data, uint64_t data_size, uint64_t data_count)
{
	uint64_t n = 0;
	while (n < data_count && f->pos + (int64_t)data_size <= SDCARD_FIXTURE_SIZE) {
		memcpy(sdcard_fixture_image + f->pos, data + n * data_size, (size_t)data_size);
		f->pos += (int64_t)data_size;
		n++;
	}
	sdcard_fixture_writes++;
	return n;
}

// ─── Tracing and the input log ──────────────────────────────────────────────

bool     io_trace_enabled;
uint32_t io_trace_device_mask;

void io_trace_event(io_device_t dev, const char *fmt, ...) { (void)dev; (void)fmt; }

uint8_t input_log_mode;
bool    input_log_applying;
bool    input_log_seeking;

void input_log_end_unverified(const char *reason) { (void)reason; }
