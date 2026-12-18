// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// M17 channels in the codeplug (core/m17/m17_codeplug.c, docs/spec/m17.md Channels) on a simulated NOR flash: the
// shared vectors (tests/vectors/channel-modes.txt, also read by the Codeplug Editor's tests), a channel's block from
// its tag, a short or missing block, another kind's channel, and a channel written as M17
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_tag.h"
#include "codeplug/codeplug_records.h"
#include "codeplug/codeplug_modes.h"
#include "m17/m17_codeplug.h"
#include "storage/storage.h"
#include "sim/sim_flash.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}

// The board's air interface (core/radio/radio_m17.c in the firmware): whether the radio runs kind 7 here
static bool fits;
bool radio_m17_fits(void) { return fits; }

#define FLASH_SIZE	0x200000u

static const hal_flash_map_t map = {
	.settings_addr = 0x11000u, .settings_size = 0x8000u, .journal_addr = 0x19000u,
	.openfw_eeprom = 0, .openfw_flash = 0x20000u, .openfw_end = FLASH_SIZE,
	.calibration_addr = 0x10000u, .calibration_size = 0x200u,
};

static band_t bands[] = { { 136000000, 174000000, true }, { 400000000, 900000000, true } };

const board_t board = { .name = "test", .bands = bands, .band_count = 2, .power_count = 9, .flash = &sim_flash };

static void fresh(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	codeplug_init();
}

static int unhex(const char *s, uint8_t *out, int max)
{
	int n = 0;

	if (strcmp(s, "-") == 0)
		return 0;
	while (s[0] != '\0' && s[1] != '\0' && n < max) {
		char b[3] = { s[0], s[1], 0 };
		out[n++] = (uint8_t)strtoul(b, NULL, 16);
		s += 2;
	}
	return n;
}

// The vectors' ALL is broadcast, which the firmware names @ALL
static const char *dest_of(const char *s) { return strcmp(s, "ALL") == 0 ? M17_DEST_ALL : s; }

static void test_vectors(void)
{
	FILE *f = fopen("../vectors/channel-modes.txt", "r");
	char line[256];
	int counted = 0;

	CHECK(f != NULL);
	if (f == NULL)
		return;
	while (fgets(line, sizeof line, f) != NULL) {
		char *w[8] = { 0 };
		char *rest = NULL;
		uint8_t b[64];
		int n = 0;

		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '#' || line[0] == '\0')
			continue;
		for (char *p = strtok_r(line, " ", &rest); p != NULL && n < 8; p = strtok_r(NULL, " ", &rest))
			w[n++] = p;
		if (strcmp(w[0], "m17conv") == 0) {
			m17_conv_t c;
			m17_conv_decode(b, unhex(w[1], b, sizeof b), &c);
			CHECK(c.can == strtoul(w[2], NULL, 16) && strcmp(c.dest, dest_of(w[3])) == 0);
			if (c.can != strtoul(w[2], NULL, 16) || strcmp(c.dest, dest_of(w[3])) != 0)
				printf("  m17conv %s: CAN %u dest \"%s\"\n", w[1], c.can, c.dest);
		} else if (strcmp(w[0], "m17enc") == 0) {
			m17_conv_t c = { (uint8_t)strtoul(w[1], NULL, 16), "" };
			uint8_t e[M17_CP_CONV_LEN];
			strcpy(c.dest, w[2]);
			CHECK(m17_conv_encode(&c, e));
			CHECK(unhex(w[3], b, sizeof b) == M17_CP_CONV_LEN && memcmp(e, b, M17_CP_CONV_LEN) == 0);
		} else {
			continue;
		}
		counted++;
	}
	fclose(f);
	CHECK(counted >= 12);
}

// What the encoder refuses: too long, or a character outside the M17 alphabet; a reflector name with its module fits
static void test_encode_refused(void)
{
	m17_conv_t c = { 0, "M17-213 A" };
	uint8_t e[M17_CP_CONV_LEN];

	CHECK(m17_conv_encode(&c, e) && memcmp(e + 1, "M17-213 A", 9) == 0);
	strcpy(c.dest, "C31AG*");
	CHECK(!m17_conv_encode(&c, e));
	strcpy(c.dest, "ABCDEFGHI");	// nine, the most
	CHECK(m17_conv_encode(&c, e));
	m17_conv_decode(e, sizeof e, &c);
	CHECK(strcmp(c.dest, "ABCDEFGHI") == 0);
}

static channel_t make(const char *name, uint32_t rx, uint32_t tx)
{
	channel_t c;

	memset(&c, 0, sizeof c);
	strncpy(c.name, name, CODEPLUG_NAME_LEN);
	c.rx_hz = rx;
	c.tx_hz = tx;
	c.mode = RADIO_MODE_DMR;
	c.rx_only = true;
	c.power = CODEPLUG_POWER_DEFAULT;
	c.color_code = 1;
	c.timeslot = 1;
	c.system = CODEPLUG_SYSTEM_NONE;
	return c;
}

static void test_conv_load(void)
{
	m17_conv_t mc = { .can = 5, .dest = "M17-213 A" }, back;
	uint8_t blk[M17_CP_CONV_LEN];
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_M17, .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX };
	channel_t c;

	fresh();
	c = make("M17 Ref", 439950000, 439950000);
	CHECK(codeplug_set_channel(10, &c));
	CHECK(m17_conv_encode(&mc, blk));
	CHECK(codeplug_tag_write(10, "M17 Ref", &t, blk, sizeof blk));
	CHECK(codeplug_channel(10, &c) && c.kind == CODEPLUG_KIND_M17 && !c.rx_only);
	// Run where the board's air interface carries M17, parked elsewhere
	fits = false;
	CHECK(!codeplug_kind_built(CODEPLUG_KIND_M17) && strcmp(codeplug_kind_name(c.kind), "M17") == 0);
	fits = true;
	CHECK(codeplug_kind_built(CODEPLUG_KIND_M17));
	CHECK(m17_conv_load(10, &c, &back) && back.can == 5 && strcmp(back.dest, "M17-213 A") == 0);
	// The VFO (number 0) has no block
	CHECK(!m17_conv_load(0, &c, &back));

	// A tag without a block: the defaults, receive only
	c = make("Bare", 439300000, 439300000);
	CHECK(codeplug_set_channel(11, &c));
	t.flags = 0;
	CHECK(codeplug_tag_write(11, "Bare", &t, NULL, 0));
	CHECK(codeplug_channel(11, &c) && c.kind == CODEPLUG_KIND_M17 && c.rx_only);
	CHECK(m17_conv_load(11, &c, &back) && back.can == 0 && strcmp(back.dest, M17_DEST_ALL) == 0);
	// A longer block from a newer writer: the fields known read as usual
	uint8_t longer[14] = { 0x23, 'C', '3', '1', 'A', 'G', ' ', ' ', ' ', ' ', 1, 2, 3, 4 };
	t.flags = CODEPLUG_TAG_TX;
	CHECK(codeplug_tag_write(11, "Bare", &t, longer, sizeof longer));
	CHECK(codeplug_channel(11, &c) && m17_conv_load(11, &c, &back) && back.can == 3 && strcmp(back.dest, "C31AG") == 0);

	// A plain channel or another kind's: no block
	channel_t plain = make("Plain", 439400000, 439400000);
	CHECK(codeplug_set_channel(12, &plain) && codeplug_channel(12, &plain) && !m17_conv_load(12, &plain, &back));
	t.kind = CODEPLUG_KIND_DSTAR;
	plain = make("DV", 439500000, 439500000);
	CHECK(codeplug_set_channel(13, &plain) && codeplug_tag_write(13, "DV", &t, NULL, 0));
	CHECK(codeplug_channel(13, &plain) && plain.kind == CODEPLUG_KIND_DSTAR && !m17_conv_load(13, &plain, &back));
}

// An M17 channel written from the radio: the safe stand-in, then the tag; a rename lets it follow
static void test_conv_save(void)
{
	m17_conv_t mc = { .can = 9, .dest = "C31AG" }, back;
	codeplug_tag_t rt;
	channel_t c, r;

	fresh();
	c = make("Save", 439950000, 439950000);
	c.mode = RADIO_MODE_M17;	// as the radio core runs it
	c.rx_only = false;
	CHECK(m17_conv_save(30, &c, &mc));
	CHECK(codeplug_channel(30, &r) && r.kind == CODEPLUG_KIND_M17 && !r.rx_only && r.mode == RADIO_MODE_DMR);
	CHECK(codeplug_tag_read(30, &rt) && rt.kind == CODEPLUG_KIND_M17 && rt.system == CODEPLUG_SYSTEM_NONE &&
	      (rt.flags & CODEPLUG_TAG_TX) != 0 && (rt.flags & CODEPLUG_TAG_BASE_OWN) == 0);
	CHECK(m17_conv_load(30, &r, &back) && back.can == 9 && strcmp(back.dest, "C31AG") == 0);
	// The record underneath is the stand-in: a reader that knows no tags sees DMR, receive only
	codeplug_tag_remove(30);
	CHECK(codeplug_channel(30, &r) && r.kind == CODEPLUG_KIND_NONE && r.mode == RADIO_MODE_DMR && r.rx_only);
	CHECK(m17_conv_save(30, &c, &mc) && codeplug_channel(30, &r) && r.kind == CODEPLUG_KIND_M17);
	strcpy(r.name, "Saved");
	r.rx_only = true;
	CHECK(codeplug_set_channel(30, &r) && codeplug_channel(30, &r) && r.kind == CODEPLUG_KIND_M17 && r.rx_only);
	CHECK(m17_conv_load(30, &r, &back) && back.can == 9 && strcmp(back.dest, "C31AG") == 0);
	// A destination the encoder refuses writes nothing
	strcpy(mc.dest, "BAD*");
	CHECK(!m17_conv_save(31, &c, &mc) && !codeplug_channel(31, &r));
}

int main(void)
{
	test_vectors();
	test_encode_refused();
	test_conv_load();
	test_conv_save();
	if (failures) {
		printf("m17CodeplugTest: %d FAILED\n", failures);
		return 1;
	}
	printf("m17CodeplugTest: all passed\n");
	return 0;
}
