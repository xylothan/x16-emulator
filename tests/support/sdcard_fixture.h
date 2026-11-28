// The in-memory card image tests/support/sdcard_fixture.c gives sdcard.c.

#ifndef SDCARD_FIXTURE_H
#define SDCARD_FIXTURE_H

#include <stdint.h>

#define SDCARD_FIXTURE_SIZE (64 * 512)

extern uint8_t  sdcard_fixture_image[SDCARD_FIXTURE_SIZE];
extern uint32_t sdcard_fixture_writes; // x16write calls

#endif // SDCARD_FIXTURE_H
