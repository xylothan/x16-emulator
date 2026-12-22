// The SD card's SPI-mode protocol, a byte at a time.
//
// ORACLE: SD Physical Layer Simplified Specification 9.10, chapter 7 (SPI
// mode), quoted by section.
//
// hwtest HW7E: Ncr as the X16's card gave it.
//
// NOT COVERED: programming time (the card is never busy), CRC ON mode (CMD59),
// CMD13 between CMD0 and the end of initialisation, the access time before a
// read's data token.

#include "support/harness.h"
#include "support/sdcard_fixture.h"

#include "savestate.h"
#include "sdcard.h"
#include "sdcard_fat.h"

#include <string.h>

// 4.5: CRC7, G(x) = x^7 + x^3 + 1, over a command's first 40 bits.
static uint8_t
crc7(const uint8_t *b)
{
	unsigned r = 0;
	for (int i = 0; i < 40; i++) {
		r = (r << 1) | ((b[i / 8] >> (7 - i % 8)) & 1);
		if (r & 0x80) r ^= 0x89;
	}
	for (int i = 0; i < 7; i++) {
		r <<= 1;
		if (r & 0x80) r ^= 0x89;
	}
	return (uint8_t)r;
}

static uint8_t
xfer(uint8_t b)
{
	return sdcard_handle(b);
}

// A command with a correct CRC, then its first response byte: the first byte
// with bit 7 clear (7.3.2.1), within 8 bytes.
static int
command(uint8_t index, uint32_t arg)
{
	uint8_t c[6] = { (uint8_t)(0x40 | index), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16),
	                 (uint8_t)(arg >> 8), (uint8_t)arg, 0 };
	c[5] = (uint8_t)(crc7(c) << 1 | 1);
	for (int i = 0; i < 6; i++) xfer(c[i]);
	for (int i = 0; i < 8; i++) {
		const uint8_t r = xfer(0xFF);
		if (!(r & 0x80)) return r;
	}
	return -1;
}

// 7.2.3: CRC16, G(x) = x^16 + x^12 + x^5 + 1.
static uint16_t
crc16(const uint8_t *b, int n)
{
	uint16_t r = 0;
	for (int i = 0; i < n * 8; i++) {
		const bool top = (r >> 15) ^ ((b[i / 8] >> (7 - i % 8)) & 1);
		r = (uint16_t)(r << 1);
		if (top) r ^= 0x1021;
	}
	return r;
}

// A command, then the $FF bytes before R1 (Ncr), with R1 in *r1.
static int
command_ncr(uint8_t index, uint32_t arg, uint8_t *r1)
{
	uint8_t c[6] = { (uint8_t)(0x40 | index), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16),
	                 (uint8_t)(arg >> 8), (uint8_t)arg, 0 };
	c[5] = (uint8_t)(crc7(c) << 1 | 1);
	for (int i = 0; i < 6; i++) xfer(c[i]);
	for (int n = 0; n < 9; n++) {
		*r1 = xfer(0xFF);
		if (!(*r1 & 0x80)) return n;
	}
	return -1;
}

// After R1: the bytes up to the start token, then n bytes and the CRC16.
static bool
data_block(uint8_t *buf, int n, uint16_t *crc)
{
	uint8_t t = 0xFF;
	for (int i = 0; i < 8 && t == 0xFF; i++) t = xfer(0xFF);
	if (t != 0xFE) return false;
	for (int i = 0; i < n; i++) buf[i] = xfer(0xFF);
	*crc = (uint16_t)(xfer(0xFF) << 8);
	*crc |= xfer(0xFF);
	return true;
}

static void
fresh_card(void)
{
	sdcard_fat_autoindex = false;
	memset(sdcard_fixture_image, 0, sizeof sdcard_fixture_image);
	sdcard_set_path("card.img");
	sdcard_select(true);
	command(0, 0);
}

static void
initialise(void)
{
	command(8, 0x1AA);
	for (int i = 0; i < 4; i++) xfer(0xFF);
	command(55, 0);
	command(41, 0x40000000);
}

static void
send_block(uint8_t token, uint8_t fill)
{
	xfer(token);
	for (int i = 0; i < 512; i++) xfer((uint8_t)(fill + i));
	xfer(0xFF);
	xfer(0xFF);
}

static bool
block_is(uint32_t lba, uint8_t fill)
{
	for (int i = 0; i < 512; i++) {
		if (sdcard_fixture_image[lba * 512 + i] != (uint8_t)(fill + i)) return false;
	}
	return true;
}

static bool
block_is_zero(uint32_t lba)
{
	for (int i = 0; i < 512; i++) {
		if (sdcard_fixture_image[lba * 512 + i]) return false;
	}
	return true;
}

// 4.5, CRC7 examples: CMD0 and CMD17 with argument 0, and CMD17's response.
static void
test_crc7_examples(void)
{
	const uint8_t cmd0[5]  = { 0x40, 0, 0, 0, 0 };
	const uint8_t cmd17[5] = { 0x51, 0, 0, 0, 0 };
	const uint8_t resp[5]  = { 0x11, 0, 0, 0x09, 0 };
	check_eq(crc7(cmd0), 0x4A, "CMD0 1001010");
	check_eq(crc7(cmd17), 0x2A, "CMD17 0101010");
	check_eq(crc7(resp), 0x33, "CMD17's response 0110011");
}

// 7.3.2.6, Table 7-5: R7 is R1, then the voltage accepted and the check
// pattern echoed; the voltage only when VHS matches.
static void
test_cmd8_echoes_its_argument(void)
{
	fresh_card();
	check_eq((uint32_t)command(8, 0x1A5), 0x01, "R1: idle");
	check_eq(xfer(0xFF), 0x00, "command version 0");
	check_eq(xfer(0xFF), 0x00, "reserved");
	check_eq(xfer(0xFF), 0x01, "2.7-3.6 V accepted");
	check_eq(xfer(0xFF), 0xA5, "the check pattern echoed");

	check_eq((uint32_t)command(8, 0x23C), 0x01, "R1: idle");
	xfer(0xFF);
	xfer(0xFF);
	check_eq(xfer(0xFF), 0x00, "low voltage range: none accepted");
	check_eq(xfer(0xFF), 0x3C, "the check pattern still echoed");

	check_eq((uint32_t)command(8, 0x3AA), 0x01, "R1: idle");
	xfer(0xFF);
	xfer(0xFF);
	check_eq(xfer(0xFF), 0x00, "two VHS bits: none accepted");
}

// 7.2.2: "The CMD8 CRC verification is always enabled." Table 7-5: an error
// gives 09h, R1 only.
static void
test_cmd8_checks_its_crc(void)
{
	fresh_card();
	const uint8_t c[6] = { 0x48, 0x00, 0x00, 0x01, 0xAA, 0x01 };
	for (int i = 0; i < 6; i++) xfer(c[i]);
	uint8_t r = 0xFF;
	for (int i = 0; i < 8 && r == 0xFF; i++) r = xfer(0xFF);
	check_eq(r, 0x09, "idle and com CRC error");
	check_eq(xfer(0xFF), 0xFF, "and nothing after it");
}

// 7.3.2.4: R3 is R1 then the OCR. 5.1: bit 31 is set once power-up has
// finished, and bit 30, CCS, is valid only then.
static void
test_cmd58_sends_r1_then_the_ocr(void)
{
	fresh_card();
	check_eq((uint32_t)command(58, 0), 0x01, "R1: idle");
	check_eq(xfer(0xFF), 0x00, "OCR bits 31-24 while powering up");
	check_eq(xfer(0xFF), 0xFF, "OCR bits 23-16: 2.8-3.6 V");
	check_eq(xfer(0xFF), 0x80, "OCR bits 15-8: 2.7-2.8 V");
	check_eq(xfer(0xFF), 0x00, "OCR bits 7-0");

	initialise();
	check_eq((uint32_t)command(58, 0), 0x00, "R1: ready");
	check_eq(xfer(0xFF), 0xC0, "powered up, SDHC");
}

// 7.2.4: "Every data block has a prefix of 'Start Block' token". After it,
// "the card will respond with a data-response token". 7.3.3.1: '010' accepted.
static void
test_cmd24_writes_one_block(void)
{
	fresh_card();
	initialise();
	check_eq((uint32_t)command(24, 3), 0x00, "R1");
	send_block(0xFE, 0x10);
	check_eq(xfer(0xFF), 0x05, "data accepted");
	check(block_is(3, 0x10), "the block is written");

	send_block(0xFE, 0x20);
	check_eq(xfer(0xFF), 0xFF, "a second block gets no data response");
	check(block_is(3, 0x10) && block_is_zero(4), "and is not written");
}

// 7.3.3.2: CMD24 takes 'Start Block' 11111110b, not CMD25's 11111100b.
static void
test_cmd24_ignores_the_multiple_token(void)
{
	fresh_card();
	initialise();
	command(24, 3);
	send_block(0xFC, 0x10);
	check(block_is_zero(3), "no block");
}

// 7.2.4: "Some errors (e.g. address out of range ...) are detected during
// programming only." 7.3.3.1: '110' write error.
static void
test_write_out_of_range_is_a_write_error(void)
{
	fresh_card();
	initialise();
	const uint32_t writes = sdcard_fixture_writes;
	check_eq((uint32_t)command(24, SDCARD_FIXTURE_SIZE / 512), 0x00, "R1 has no error");
	send_block(0xFE, 0x10);
	check_eq(xfer(0xFF), 0x0D, "data rejected: write error");
	check_eq(sdcard_fixture_writes, writes, "nothing written");
}

// 7.2.4, 7.3.3.2: CMD25 takes blocks after 'Start Block' 11111100b until
// 'Stop Tran' 11111101b.
static void
test_cmd25_writes_blocks_until_stop_tran(void)
{
	fresh_card();
	initialise();
	check_eq((uint32_t)command(25, 5), 0x00, "R1");
	send_block(0xFC, 0x30);
	check_eq(xfer(0xFF), 0x05, "first block accepted");
	send_block(0xFC, 0x40);
	check_eq(xfer(0xFF), 0x05, "second block accepted");
	xfer(0xFD);
	check_eq(xfer(0xFF), 0xFF, "not busy");
	check(block_is(5, 0x30), "the first block at the address");
	check(block_is(6, 0x40), "the second at the next");

	send_block(0xFC, 0x50);
	check_eq(xfer(0xFF), 0xFF, "after Stop Tran a block gets no data response");
	check(block_is_zero(7), "and is not written");
}

// 7.3.3.2: Stop Tran is one byte; the command after it is taken at once.
static void
test_stop_tran_is_one_byte(void)
{
	fresh_card();
	initialise();
	command(25, 5);
	send_block(0xFC, 0x30);
	xfer(0xFF);
	xfer(0xFD);
	check_eq((uint32_t)command(13, 0), 0x00, "the next command is taken");
}

// 7.3.3.1: "In case of any error ... during Write Multiple Block operation,
// the host shall stop the data transmission using CMD12."
static void
test_cmd12_ends_cmd25(void)
{
	fresh_card();
	initialise();
	command(25, SDCARD_FIXTURE_SIZE / 512 - 1);
	send_block(0xFC, 0x60);
	check_eq(xfer(0xFF), 0x05, "the last block accepted");
	send_block(0xFC, 0x70);
	check_eq(xfer(0xFF), 0x0D, "the one past the end rejected");
	check_eq((uint32_t)command(12, 0), 0x00, "CMD12 taken");
	send_block(0xFC, 0x80);
	check_eq(xfer(0xFF), 0xFF, "no block taken after it");
}

// A state saved between two of CMD25's blocks carries on taking them.
static void
test_a_state_keeps_the_write(void)
{
	fresh_card();
	initialise();
	command(25, 9);

	ss_writer w;
	ss_writer_init(&w, false, NULL);
	sdcard_state_save(&w);
	command(13, 0);

	ss_reader r = { 0 };
	r.data = w.data;
	r.len  = w.len;
	sdcard_state_load(&r);
	ss_writer_free(&w);

	send_block(0xFC, 0x90);
	check_eq(xfer(0xFF), 0x05, "block accepted after the load");
	check(block_is(9, 0x90), "and written");
}

static void
test_crc16_check_value(void)
{
	check_eq(crc16((const uint8_t *)"123456789", 9), 0x31C3, "7.2.3 polynomial, zero seed");
}

static void
test_ncr_before_r1(void)
{
	fresh_card();
	initialise();
	uint8_t r1;
	check_eq(command_ncr(58, 0, &r1), 1, "CMD58: one $FF before R1");
	for (int i = 0; i < 4; i++) xfer(0xFF);
	check_eq(command_ncr(13, 0, &r1), 1, "CMD13: one");
	xfer(0xFF);
	check_eq(command_ncr(17, 0, &r1), 2, "CMD17: two");
	check_eq(r1, 0x00, "CMD17: R1 ready");
}

// 5.2, 5.3, 7.2.6: a register sent as a data block, its CRC7 in its last byte.
static void
check_register(uint8_t index, const char *what)
{
	uint8_t  reg[16];
	uint16_t crc = 0;
	uint8_t  r1;
	check_eq(command_ncr(index, 0, &r1), 2, what);
	check_eq(r1, 0x00, what);
	check(data_block(reg, 16, &crc), what);
	check_eq(crc, crc16(reg, 16), what);
	unsigned r = 0;
	for (int i = 0; i < 120; i++) {
		r = (r << 1) | ((reg[i / 8] >> (7 - i % 8)) & 1);
		if (r & 0x80) r ^= 0x89;
	}
	for (int i = 0; i < 7; i++) {
		r <<= 1;
		if (r & 0x80) r ^= 0x89;
	}
	check_eq(reg[15], (uint8_t)(r << 1 | 1), what);
}

static void
test_csd_and_cid_carry_their_crcs(void)
{
	fresh_card();
	initialise();
	check_register(9, "CMD9 CSD");
	xfer(0xFF);
	check_register(10, "CMD10 CID");
}

static void
test_a_read_carries_its_crc16(void)
{
	fresh_card();
	initialise();
	for (int i = 0; i < 512; i++) sdcard_fixture_image[512 + i] = (uint8_t)(i * 7 + 3);
	uint8_t  r1;
	uint8_t  buf[512];
	uint16_t crc = 0;
	command_ncr(17, 1, &r1);
	check(data_block(buf, 512, &crc), "CMD17: a data block");
	check(memcmp(buf, &sdcard_fixture_image[512], 512) == 0, "block 1's bytes");
	check_eq(crc, crc16(buf, 512), "its CRC16");
}

int
main(void)
{
	test_crc7_examples();
	test_crc16_check_value();
	test_ncr_before_r1();
	test_csd_and_cid_carry_their_crcs();
	test_a_read_carries_its_crc16();
	test_cmd8_echoes_its_argument();
	test_cmd8_checks_its_crc();
	test_cmd58_sends_r1_then_the_ocr();
	test_cmd24_writes_one_block();
	test_cmd24_ignores_the_multiple_token();
	test_write_out_of_range_is_a_write_error();
	test_cmd25_writes_blocks_until_stop_tran();
	test_stop_tran_is_one_byte();
	test_cmd12_ends_cmd25();
	test_a_state_keeps_the_write();
	return x16_test_summary("sdcard_spi");
}
