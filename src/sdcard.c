// Commander X16 Emulator
// Copyright (c) 2019 Michael Steil
// Copyright (c) 2020 Frank van den Hoef
// All rights reserved. License: 2-clause BSD
#ifndef __APPLE__
#ifndef _MSC_VER
#define _XOPEN_SOURCE   600
#define _POSIX_C_SOURCE 1
#endif
#endif

#include <limits.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "compat.h"
#include "sdcard.h"
#include "sdcard_fat.h"
#include "io_trace.h"
#include "files.h"
#include "savestate.h"
#include "input_log.h"

//#define VERBOSE 1

// MMC/SD command (SPI mode)
enum {
	CMD0   = 0,         // GO_IDLE_STATE
	CMD1   = 1,         // SEND_OP_COND
	ACMD41 = 0x80 | 41, // SEND_OP_COND (SDC)
	CMD8   = 8,         // SEND_IF_COND
	CMD9   = 9,         // SEND_CSD
	CMD10  = 10,        // SEND_CID
	CMD12  = 12,        // STOP_TRANSMISSION
	CMD13  = 13,        // SEND_STATUS
	ACMD13 = 0x80 | 13, // SD_STATUS (SDC)
	CMD16  = 16,        // SET_BLOCKLEN
	CMD17  = 17,        // READ_SINGLE_BLOCK
	CMD18  = 18,        // READ_MULTIPLE_BLOCK
	CMD23  = 23,        // SET_BLOCK_COUNT
	ACMD23 = 0x80 | 23, // SET_WR_BLK_ERASE_COUNT (SDC)
	CMD24  = 24,        // WRITE_BLOCK
	CMD25  = 25,        // WRITE_MULTIPLE_BLOCK
	CMD32  = 32,        // ERASE_WR_BLK_START
	CMD33  = 33,        // ERASE_WR_BLK_END
	CMD38  = 38,        // ERASE
	CMD55  = 55,        // APP_CMD
	CMD58  = 58,        // READ_OCR
};

static char sdcard_path[PATH_MAX] = "";
static struct x16file *sdcard_file = NULL;
bool sdcard_attached = false;

static uint8_t rxbuf[3 + 512];
static int rxbuf_idx;
static uint32_t lba;
static uint8_t last_cmd;
static bool is_acmd = false;
static bool is_idle = true;
static bool is_initialized = false;
static bool ongoing_multiblock_read = false;

// A write command's data blocks (Physical Layer Simplified Specification 9.10,
// 7.2.4): CMD24 takes one 'Start Block' token's block, CMD25 'Start Block'
// tokens' blocks until a 'Stop Tran' token (7.3.3.2).
enum {
	WRITE_NONE,
	WRITE_SINGLE,
	WRITE_MULTIPLE,
};
static uint8_t write_state = WRITE_NONE;

#define TOKEN_START_BLOCK       0xFE
#define TOKEN_START_BLOCK_MULTI 0xFC
#define TOKEN_STOP_TRAN         0xFD
// Data response token, 7.3.3.1: xxx0sss1.
#define DATA_ACCEPTED    0x05
#define DATA_WRITE_ERROR 0x0D

static const uint8_t *response = NULL;
static int response_length = 0;
static int response_counter = 0;
// Bytes of $FF still to go before a command's response (Ncr, 7.5.4).
static uint8_t ncr = 0;

static bool selected = false;

// Session counters — reset in sdcard_attach()/sdcard_detach().
static uint64_t stat_blocks_read    = 0;
static uint64_t stat_blocks_written = 0;
static uint64_t stat_bytes_read     = 0;
static uint64_t stat_bytes_written  = 0;
static uint32_t stat_commands       = 0;

static sdcard_history_entry_t history[SDCARD_HISTORY_SIZE];
static int                    history_head  = 0; // next slot to write
static int                    history_count = 0;

void
sdcard_history_clear(void)
{
	history_head  = 0;
	history_count = 0;
}

int
sdcard_history_count(void)
{
	return history_count;
}

const sdcard_history_entry_t *
sdcard_history_at(int i)
{
	if (i < 0 || i >= history_count) {
		return NULL;
	}
	int slot = (history_head - 1 - i + SDCARD_HISTORY_SIZE) % SDCARD_HISTORY_SIZE;
	return &history[slot];
}

static void
history_note(uint32_t lba_val, bool is_write)
{
	const sdcard_fat_file_t *f   = NULL;
	uint64_t                 off = 0;
	sdcard_fat_region_t      reg = sdcard_fat_lookup(lba_val, &f, &off);
	const char              *p   = (f != NULL && f->path != NULL) ? f->path : "";
	uint32_t                 cmd = last_cmd & 0x3F;

	if (history_count > 0) {
		sdcard_history_entry_t *last = &history[(history_head - 1 + SDCARD_HISTORY_SIZE) % SDCARD_HISTORY_SIZE];
		if (last->is_write == is_write && last->region == (uint8_t)reg &&
		    lba_val == last->first_lba + last->blocks && strcmp(last->path, p) == 0) {
			last->blocks++;
			return;
		}
	}

	sdcard_history_entry_t *e = &history[history_head];
	e->is_write  = is_write;
	e->first_lba = lba_val;
	e->blocks    = 1;
	e->region    = (uint8_t)reg;
	e->offset    = off;
	e->command   = cmd;
	snprintf(e->path, sizeof(e->path), "%s", p);

	history_head = (history_head + 1) % SDCARD_HISTORY_SIZE;
	if (history_count < SDCARD_HISTORY_SIZE) {
		history_count++;
	}
}

void
sdcard_set_path(char const *path)
{
	sdcard_detach();

	strncpy(sdcard_path, path, PATH_MAX);
	sdcard_path[PATH_MAX-1] = '\0';

	sdcard_attach();
}

bool
sdcard_path_is_set()
{
	return strlen(sdcard_path) > 0;
}

const char *
sdcard_get_path(void)
{
	return sdcard_path;
}

void
sdcard_attach()
{
	if (!sdcard_attached && sdcard_path_is_set()) {
		sdcard_file = x16open(sdcard_path, "r+b");
		if(sdcard_file == NULL) {
			printf("Cannot open SDCard file %s!\n", sdcard_path);
			return;
		}

		printf("SD card attached.\n");
		sdcard_attached = true;
		is_initialized  = false;

		// Reset session counters.
		stat_blocks_read    = 0;
		stat_blocks_written = 0;
		stat_bytes_read     = 0;
		stat_bytes_written  = 0;
		stat_commands       = 0;
		sdcard_history_clear();

		// Build the FAT index (best-effort; failure is non-fatal).
		if (sdcard_fat_autoindex) {
			sdcard_fat_build(sdcard_file);
		}
	}
}

// Rebuild the filesystem index over the attached image. The debugger offers
// this because the index goes stale as soon as the machine writes to a FAT or
// a directory, and it lives here rather than in the UI because the card owns
// the file handle the index has to borrow.
bool
sdcard_reindex()
{
	if (!sdcard_attached || sdcard_file == NULL) {
		return false;
	}
	if (sdcard_fat_ready() && sdcard_fat_rebuild()) {
		return true;
	}
	sdcard_fat_free();
	return sdcard_fat_build(sdcard_file);
}

void
sdcard_detach()
{
	if (sdcard_attached) {
		sdcard_fat_free();
		x16close(sdcard_file);
		sdcard_file = NULL;

		printf("SD card detached.\n");
		sdcard_attached = false;

		// Reset session counters.
		stat_blocks_read    = 0;
		stat_blocks_written = 0;
		stat_bytes_read     = 0;
		stat_bytes_written  = 0;
		stat_commands       = 0;
		sdcard_history_clear();
	}
}

void
sdcard_select(bool select)
{
	selected = select;
	rxbuf_idx = 0;
#if defined(VERBOSE) && VERBOSE >= 2
	printf("*** SD card select: %u\n", select);
#endif
}

// CRC7 with polynomial x^7 + x^3 + 1 (4.5), as a register's last byte or a
// command's sixth carries it in bits 7-1.
static uint8_t
crc7(const uint8_t *p, int n)
{
	uint8_t crc = 0;
	for (int i = 0; i < n; i++) {
		for (int b = 7; b >= 0; b--) {
			const uint8_t bit = ((p[i] >> b) & 1) ^ (crc >> 6);
			crc = (uint8_t)((crc << 1) & 0x7F);
			if (bit) crc ^= 0x09;
		}
	}
	return crc;
}

// CRC16 with polynomial x^16 + x^12 + x^5 + 1 and a zero seed (7.2.3), sent
// high byte first after a data block.
static uint16_t
crc16(const uint8_t *p, int n)
{
	uint16_t crc = 0;
	for (int i = 0; i < n; i++) {
		crc ^= (uint16_t)(p[i] << 8);
		for (int b = 0; b < 8; b++) {
			crc = (crc & 0x8000) ? (uint16_t)(crc << 1 ^ 0x1021) : (uint16_t)(crc << 1);
		}
	}
	return crc;
}

// A 16-byte register sent as a data block (7.2.6): its CRC7 in its last byte,
// then the block's CRC16.
static void
seal_register(uint8_t *reg)
{
	reg[15] = (uint8_t)(crc7(reg, 15) << 1 | 1);
	const uint16_t c = crc16(reg, 16);
	reg[16] = (uint8_t)(c >> 8);
	reg[17] = (uint8_t)c;
}

static void
set_response_csd(void)
{
	static uint8_t rr[] = {
		0x00, // R1 response
		0xff, // dummy
		0xfe, // begin block
		0x40, // CSD_STRUCTURE [7:6] = 1, RESERVED [5:0] = 0
		0x0e, // TAAC = 0x0e
		0x00, // NSAC = 0x00
		0x32, // TRAN_SPEED = 0x32
		0x5b, // CCC (11:4)
		0x59, // CCC (3:0) [7-4], READ_BL_LEN [3-0]
		0x00, // READ_BL_PARTIAL [7], WRITE_BLK_MISALIGN [6], READ_BLK_MISALIGN [5], DSR_IMP [4], RESERVED [3:0]
		0x00, // RESERVED [7:6], C_SIZE(21:16) [5:0]
		0x00, // C_SIZE(15:8)
		0x00, // C_SIZE(7:0)
		0x7f, // RESERVED [7], ERASE_BLK_EN[6], SECTOR_SIZE(6:1) [5:0]
		0x80, // SECTOR_SIZE(0) [7], WP_GRP_SIZE [6:0]
		0x0a, // WP_GRP_ENABLE [7], RESERVED [6:5], R2W_FACTOR [4:2], WRITE_BL_LEN (3:2) [1:0]
		0x40, // WRITE_BL_LEN (1:0) [7:6], WRITE_BL_PARTIAL [5], RESERVED [4:0]
		0x00, // FILE_FORMAT_GRP [7] = 0, COPY [6], PERM_WRITE_PROTECT [5], TMP_WRITE_PROTECT [4], RESERVED [3:0]
		0x01, // CRC[7:1], ALWAYS_1 [0]
		0x00, 0x00 // CRC16
		};
	uint64_t c_size = (x16size(sdcard_file) >> 19)-1;
	rr[10] = (rr[10] & 0xC0) | ((c_size >> 16) & 0x3f);
	rr[11] = (c_size >> 8) & 0xff;
	rr[12] = c_size & 0xff;
	seal_register(&rr[3]);

	response = rr;
	response_length = sizeof rr;
}

// CID (5.2): MID, OID, PNM, PRV, PSN, MDT 2026-01.
static void
set_response_cid(void)
{
	static uint8_t rr[] = {
		0x00, // R1 response
		0xff, // dummy
		0xfe, // begin block
		0x00, 'X', 'E', 'X', '1', '6', 'E', 'M', 0x10,
		0x00, 0x00, 0x00, 0x01, 0x01, 0xA1, 0x01,
		0x00, 0x00 // CRC16
		};
	seal_register(&rr[3]);

	response = rr;
	response_length = sizeof rr;
}

static void
set_response_r1(void)
{
	static uint8_t r1;
	r1 = is_idle ? 1 : 0;
	response = &r1;
	response_length = 1;
}

static void
set_response_r2(void)
{
	if (is_initialized) {
		static const uint8_t r2[] = {0x00, 0x00};
		response = r2;
		response_length = sizeof(r2);
	} else {
		static const uint8_t r2[] = {0x1F, 0xFF};
		response = r2;
		response_length = sizeof(r2);
	}
}

// R3, 7.3.2.4: R1, then the OCR (5.1). Bit 31 is set once power-up has
// finished, and only then does bit 30, CCS, say the card is SDHC. 2.7-3.6 V.
static void
set_response_r3(void)
{
	static uint8_t r3[5];
	r3[0] = is_idle ? 1 : 0;
	r3[1] = is_initialized ? 0xC0 : 0x00;
	r3[2] = 0xFF;
	r3[3] = 0x80;
	r3[4] = 0x00;
	response = r3;
	response_length = sizeof(r3);
}

// R7, 7.3.2.6 and Table 7-5: R1, then the voltage accepted and the check
// pattern echoed from CMD8's argument. The voltage echoes only when VHS has one
// bit set and it is one the card supports: 0001b, 2.7-3.6 V.
static void
set_response_r7(void)
{
	static uint8_t r7[5];
	const uint8_t vhs = rxbuf[3] & 0x0F;
	r7[0] = is_idle ? 1 : 0;
	r7[1] = 0x00;
	r7[2] = 0x00;
	r7[3] = vhs == 0x01 ? vhs : 0x00;
	r7[4] = rxbuf[4];
	response = r7;
	response_length = sizeof(r7);
}

// The CRC7 of a command's first five bytes, as its sixth byte carries it in
// bits 7-1 (4.5).
static uint8_t
command_crc7(const uint8_t *cmd)
{
	return crc7(cmd, 5);
}

// ── Trace helpers ─────────────────────────────────────────────────────────────
// All trace work is gated on io_trace_wants(); the helpers are no-ops when the
// ring is not capturing SD events so the hot path costs one branch.

// Emit a "read lba=N <region or path>" event.  Called after data actually
// moves; safe to call from loadBlock() and the write handler.
static void
trace_block(uint32_t lba_val, bool is_write)
{
	if (!io_trace_wants(IO_DEV_SDCARD)) {
		return;
	}
	const char              *verb = is_write ? "write" : "read";
	const sdcard_fat_file_t *f    = NULL;
	uint64_t                 off  = 0;
	sdcard_fat_region_t      reg  = sdcard_fat_lookup(lba_val, &f, &off);

	if ((reg == SDCARD_FAT_REGION_FILE || reg == SDCARD_FAT_REGION_DIR) && f != NULL) {
		io_trace_event(IO_DEV_SDCARD, "%s lba=%u %s+%u",
		               verb, lba_val, f->path, (uint32_t)off);
		return;
	}
	const char *tag = NULL;
	switch (reg) {
		case SDCARD_FAT_REGION_FAT:      tag = "<FAT>";           break;
		case SDCARD_FAT_REGION_ROOTDIR:  tag = "<root dir>";      break;
		case SDCARD_FAT_REGION_MBR:      tag = "<MBR>";           break;
		case SDCARD_FAT_REGION_RESERVED: tag = "<boot/reserved>"; break;
		case SDCARD_FAT_REGION_FREE:     tag = "<unallocated>";   break;
		default:                         tag = NULL;              break;
	}
	if (tag != NULL) {
		io_trace_event(IO_DEV_SDCARD, "%s lba=%u %s", verb, lba_val, tag);
	} else {
		io_trace_event(IO_DEV_SDCARD, "%s lba=%u", verb, lba_val);
	}
}

// Emit a decoded command event.  Called after the switch so that lba is
// already updated for CMD17/18/24.  The argument bytes are still in rxbuf[1..4].
static void
trace_command(void)
{
	if (!io_trace_wants(IO_DEV_SDCARD)) {
		return;
	}
	uint8_t  cmd  = last_cmd;
	uint32_t arg  = ((uint32_t)rxbuf[1] << 24) | ((uint32_t)rxbuf[2] << 16)
	              | ((uint32_t)rxbuf[3] <<  8)  |  (uint32_t)rxbuf[4];
	uint8_t  num  = cmd & 0x3Fu;

	if (cmd & 0x80u) {
		// ACMD
		switch (cmd) {
			case ACMD41:
				io_trace_event(IO_DEV_SDCARD, "ACMD41 SD_SEND_OP_COND");
				break;
			default:
				io_trace_event(IO_DEV_SDCARD, "ACMD%u arg=0x%08X", num, arg);
				break;
		}
		return;
	}
	switch (cmd) {
		case CMD0:  io_trace_event(IO_DEV_SDCARD, "CMD0 GO_IDLE_STATE");               break;
		case CMD1:  io_trace_event(IO_DEV_SDCARD, "CMD1 SEND_OP_COND");                break;
		case CMD8:  io_trace_event(IO_DEV_SDCARD, "CMD8 SEND_IF_COND");                break;
		case CMD9:  io_trace_event(IO_DEV_SDCARD, "CMD9 SEND_CSD");                    break;
		case CMD10: io_trace_event(IO_DEV_SDCARD, "CMD10 SEND_CID");                   break;
		case CMD12: io_trace_event(IO_DEV_SDCARD, "CMD12 STOP_TRANSMISSION");          break;
		case CMD13: io_trace_event(IO_DEV_SDCARD, "CMD13 SEND_STATUS");                break;
		case CMD16: io_trace_event(IO_DEV_SDCARD, "CMD16 SET_BLOCKLEN len=%u", arg);   break;
		case CMD17: io_trace_event(IO_DEV_SDCARD, "CMD17 READ_SINGLE_BLOCK lba=%u",    arg); break;
		case CMD18: io_trace_event(IO_DEV_SDCARD, "CMD18 READ_MULTIPLE_BLOCK lba=%u",  arg); break;
		case CMD24: io_trace_event(IO_DEV_SDCARD, "CMD24 WRITE_BLOCK lba=%u",          arg); break;
		case CMD25: io_trace_event(IO_DEV_SDCARD, "CMD25 WRITE_MULTIPLE_BLOCK lba=%u", arg); break;
		case CMD55: io_trace_event(IO_DEV_SDCARD, "CMD55 APP_CMD");                    break;
		case CMD58: io_trace_event(IO_DEV_SDCARD, "CMD58 READ_OCR");                   break;
		default:
			io_trace_event(IO_DEV_SDCARD, "CMD%u arg=0x%08X", num, arg);
			break;
	}
}

// Return length of reply
static int loadBlock(uint8_t *dest)
{
	int response_length = 0;

	dest[0] = 0xFE; // Data token for CMD17/18
#ifdef VERBOSE
	printf("*** SD Reading LBA %d\n", lba);
#endif
	if ((Sint64)lba * 512 >= x16size(sdcard_file)) {
		dest[0] = 0x08; // Error token: out of range
		if (io_trace_wants(IO_DEV_SDCARD)) {
			io_trace_event(IO_DEV_SDCARD, "ERROR read lba=%u out of range", lba);
		}
		response_length = 1;
	} else {
		x16seek(sdcard_file, (Sint64)lba * 512, XSEEK_SET);
		int bytes_read = x16read(sdcard_file, &dest[1], 1, 512);
		if (bytes_read != 512) {
			printf("Warning: short read!\n");
		}
		stat_blocks_read++;
		stat_bytes_read += 512;
		sdcard_fat_note_access(lba, false, 512);
		history_note(lba, false);
		trace_block(lba, false);
		const uint16_t c = crc16(&dest[1], 512);
		dest[513] = (uint8_t)(c >> 8);
		dest[514] = (uint8_t)c;
		response_length = 1 + 512 + 2;
	}
	return response_length;
}

// A data block for a write command, from rxbuf[1]. Returns the data response
// token. An address out of range is found only while programming (7.2.4), and
// reported as a write error: the data response carries only CRC and write
// errors.
static uint8_t
write_block(void)
{
#ifdef VERBOSE
	printf("*** SD Writing LBA %d\n", lba);
#endif
	if ((Sint64)lba * 512 >= x16size(sdcard_file)) {
		if (io_trace_wants(IO_DEV_SDCARD)) {
			io_trace_event(IO_DEV_SDCARD, "ERROR write lba=%u out of range", lba);
		}
		return DATA_WRITE_ERROR;
	}
	// A state does not hold the image, so a write ends what can be replayed,
	// and a replay reaching it leaves the image alone.
	if (input_log_is_recording()) {
		input_log_end_unverified("SD card write");
	}
	int bytes_written = 512;
	if (input_log_mode != INPUT_LOG_REPLAYING) {
		x16seek(sdcard_file, (Sint64)lba * 512, XSEEK_SET);
		bytes_written = (int)x16write(sdcard_file, rxbuf + 1, 1, 512);
	}
	if (bytes_written != 512) {
		printf("Warning: short write!\n");
	}
	stat_blocks_written++;
	stat_bytes_written += 512;
	sdcard_fat_note_access(lba, true, 512);
	history_note(lba, true);
	trace_block(lba, true);
	return DATA_ACCEPTED;
}

static void
set_data_response(uint8_t token)
{
	static uint8_t data_response;
	data_response = token;
	response = &data_response;
	response_length = 1;
	response_counter = 0;
	ncr = 0;
}

uint8_t
sdcard_handle(uint8_t inbyte)
{
	if (!selected || (sdcard_file == NULL)) {
		return 0xFF;
	}
	// printf("sdcard_handle: %02X\n", inbyte);

	uint8_t outbyte = 0xFF;

	if (rxbuf_idx == 0 && inbyte == 0xFF) {
		// send response data
		if (response && ncr > 0) {
			ncr--;
		} else if (response) {
			outbyte = response[response_counter++];
			if (response_counter == response_length) {
				if (ongoing_multiblock_read) {
					static uint8_t read_multiblock_next_response[1 + 512 + 2];
					// Prepare next multiblock reply
					lba++;
					response_length = loadBlock(&read_multiblock_next_response[0]);
					// Stop multiblock read if error
					if (response_length == 1) {
						ongoing_multiblock_read = false;
					}
					response = read_multiblock_next_response;
					response_counter = 0;
				} else  {
					response = NULL;
					ongoing_multiblock_read = false;
				}
			}
		}

	} else {
		rxbuf[rxbuf_idx++] = inbyte;

		if (rxbuf_idx == 1 && write_state == WRITE_MULTIPLE && inbyte == TOKEN_STOP_TRAN) {
			// The card is not busy: programming takes no time here.
			rxbuf_idx   = 0;
			write_state = WRITE_NONE;
			response    = NULL;
		} else if ((rxbuf[0] & 0xC0) == 0x40 && rxbuf_idx == 6) {
			rxbuf_idx = 0;

			// Check for start-bit + transmission bit
			if ((rxbuf[0] & 0xC0) != 0x40) {
				response = NULL;
				return 0xFF;
			}
			// CMD8's CRC is checked even with CRC off (7.2.2).
			const bool crc_ok = (rxbuf[5] >> 1) == command_crc7(rxbuf);
			rxbuf[0] &= 0x3F;
			// A command ends the blocks a write command was taking.
			write_state = WRITE_NONE;

			// Use upper command bit to indicate this is an ACMD
			if (is_acmd) {
				rxbuf[0] |= 0x80;
				is_acmd = false;
			}

			last_cmd = rxbuf[0];
			stat_commands++;

#if defined(VERBOSE) && VERBOSE >= 2
			printf("*** SD %sCMD%d -> Response:", (rxbuf[0] & 0x80) ? "A" : "", rxbuf[0] & 0x3F);
#endif
			switch (rxbuf[0]) {
				case CMD0: {
					// GO_IDLE_STATE: Resets the SD Memory Card
					is_idle = true;
					set_response_r1();
					break;
				}

				case CMD8: {
					// SEND_IF_COND: Sends SD Memory Card interface condition that includes host supply voltage
					if (crc_ok) {
						set_response_r7();
					} else {
						// Table 7-5: R1 only, with the CRC error.
						static uint8_t r1_crc;
						r1_crc = (is_idle ? 1 : 0) | 0x08;
						response = &r1_crc;
						response_length = 1;
					}
					break;
				}

				case CMD9: {
					// SEND_CSD: Sends card-specific data
					set_response_csd();
					break;
				}

				case CMD10: {
					// SEND_CID: Sends the card identification
					set_response_cid();
					break;
				}

				case ACMD41: {
					// SD_SEND_OP_COND: Sends host capacity support information and activated the card's initialization process
					is_idle = false;
					is_initialized = true;
					set_response_r1();
					break;
				}

				case CMD12: {
					// STOP_TRANSMISSION: Abort ongoing multiple block read
					ongoing_multiblock_read = false;
					set_response_r1();
					break;
				}

				case CMD13: {
					// SEND_STATUS: Asks the selected card to send its status register
					set_response_r2();
					break;
				}
				case CMD16: {
					// SET_BLOCKLEN: In case of non-SDHC card, this sets the block length. Block length of SDHC/SDXC cards are fixed to 512 bytes.
					set_response_r1();
					break;
				}
				case CMD18: {
					// READ_MULTIPLE_BLOCK
					ongoing_multiblock_read = true;
					// Fallthrough
				}
				case CMD17: {
					// READ_SINGLE_BLOCK
					lba = (rxbuf[1] << 24) | (rxbuf[2] << 16) | (rxbuf[3] << 8) | rxbuf[4];
					static uint8_t read_block_response[2 + 512 + 2];
					read_block_response[0] = 0; // R1 response to command
					response_length = 1 + loadBlock(&read_block_response[1]);
					// Stop multiblock read if error
					if (response_length == 2) {
						ongoing_multiblock_read = false;
					}
					response = read_block_response;
					break;
				}

				case CMD24:
				case CMD25: {
					// WRITE_BLOCK, WRITE_MULTIPLE_BLOCK
					lba = (rxbuf[1] << 24) | (rxbuf[2] << 16) | (rxbuf[3] << 8) | rxbuf[4];
					write_state = rxbuf[0] == CMD24 ? WRITE_SINGLE : WRITE_MULTIPLE;
					set_response_r1();
					break;
				}

				case CMD55: {
					// APP_CMD: Next command is an application specific command
					is_acmd = true;
					set_response_r1();
					break;
				}

				case CMD58: {
					// READ_OCR: Read the OCR register of the card
					set_response_r3();
					break;
				}

				default: {
					set_response_r1();
					break;
				}
			}
			response_counter = 0;
			// hwtest HW7E: the card sent one $FF before R1, two before the
			// R1 of a command that sends a data block.
			ncr = (last_cmd == CMD9 || last_cmd == CMD10 || last_cmd == CMD17 || last_cmd == CMD18) ? 2 : 1;
			trace_command();

#if defined(VERBOSE) && VERBOSE >= 2
			for (int i = 0; i < (response_length < 16 ? response_length : 16); i++) {
				printf(" %02X", response[i]);
			}
			printf("\n");
#endif

		} else if (rxbuf_idx == 515) {
			rxbuf_idx = 0;
			const uint8_t token = write_state == WRITE_MULTIPLE ? TOKEN_START_BLOCK_MULTI : TOKEN_START_BLOCK;
			if (write_state != WRITE_NONE && rxbuf[0] == token) {
				set_data_response(write_block());
				if (write_state == WRITE_SINGLE) {
					write_state = WRITE_NONE;
				} else {
					lba++;
				}
			}
		}
	}
	return outbyte;
}

void
sdcard_debug_get_state(sdcard_debug_state_t *out)
{
	if (out == NULL) {
		return;
	}
	out->attached              = sdcard_attached;
	out->selected              = selected;
	out->image_path            = sdcard_path;
	out->image_size            = sdcard_file ? x16size(sdcard_file) : -1;
	out->last_cmd              = last_cmd & 0x3F;
	out->last_cmd_is_acmd      = (last_cmd & 0x80) != 0;
	out->last_lba              = lba;
	out->is_idle               = is_idle;
	out->is_initialized        = is_initialized;
	out->ongoing_multiblock_read = ongoing_multiblock_read;
	out->response_length       = response_length;
	out->response_counter      = response_counter;
	out->blocks_read           = stat_blocks_read;
	out->blocks_written        = stat_blocks_written;
	out->bytes_read            = stat_bytes_read;
	out->bytes_written         = stat_bytes_written;
	out->commands              = stat_commands;
}

// ─── Save states ─────────────────────────────────────────────────────────────
//
// The card's command state machine: the command being received, the block
// address, the init/idle state, and a response part-way through being clocked
// out. The response points into one of several function-local buffers, so its
// remaining bytes are saved by value and a load replays them from a buffer of
// its own; the next command points it back at the usual places.
//
// The image's contents are not saved. A state restores where the machine was in
// talking to the card, not what is on it.

static uint8_t loaded_response[2 + 512 + 2];

void
sdcard_state_save(ss_writer *w)
{
	ss_begin(w, "SD  ", 3);
	ss_put(w, rxbuf, sizeof rxbuf);
	ss_put_u32(w, (uint32_t)rxbuf_idx);
	ss_put_u32(w, lba);
	ss_put_u8(w, last_cmd);
	ss_put_bool(w, is_acmd);
	ss_put_bool(w, is_idle);
	ss_put_bool(w, is_initialized);
	ss_put_bool(w, ongoing_multiblock_read);
	ss_put_bool(w, selected);
	// The response's bytes travel at a fixed size, so the chunk's length does
	// not depend on whether one is pending.
	uint8_t resp[sizeof loaded_response];
	memset(resp, 0, sizeof resp);
	int resp_len = 0;
	if (response != NULL && response_length > 0 && response_length <= (int)sizeof resp) {
		resp_len = response_length;
		memcpy(resp, response, (size_t)resp_len);
	}
	ss_put_bool(w, response != NULL);
	ss_put_u32(w, (uint32_t)resp_len);
	ss_put_u32(w, (uint32_t)response_counter);
	ss_put(w, resp, sizeof resp);
	ss_put_u8(w, write_state);
	ss_put_u8(w, ncr);
	ss_end(w);
}

void
sdcard_state_load(ss_reader *r)
{
	const int version = ss_open(r, "SD  ");
	ss_get(r, rxbuf, sizeof rxbuf);
	rxbuf_idx               = (int)ss_get_u32(r);
	lba                     = ss_get_u32(r);
	last_cmd                = ss_get_u8(r);
	is_acmd                 = ss_get_bool(r);
	is_idle                 = ss_get_bool(r);
	is_initialized          = ss_get_bool(r);
	ongoing_multiblock_read = ss_get_bool(r);
	selected                = ss_get_bool(r);
	const bool has_response = ss_get_bool(r);
	response_length         = (int)ss_get_u32(r);
	response_counter        = (int)ss_get_u32(r);
	ss_get(r, loaded_response, sizeof loaded_response);
	response = has_response ? loaded_response : NULL;
	// Version 2 adds the write state. Before it, a CMD24 was told apart by
	// last_cmd, and no CMD25 took blocks.
	if (version >= 2) {
		write_state = ss_get_u8(r);
	} else {
		write_state = last_cmd == CMD24 ? WRITE_SINGLE : WRITE_NONE;
	}
	ncr = version >= 3 ? ss_get_u8(r) : 0;
	ss_close(r);
}
