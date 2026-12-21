// SPDX-License-Identifier: GPL-3.0-or-later
// The TETRA receiver's view and its list of groups (core/tetra/tetra_rx.c); the parts below have tests of their own
#include <stdio.h>
#include <string.h>
#include "tetra/tetra_rx.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static tetra_rx_t m;
static tetra_view_t v;
static tetra_heard_t g;
static uint32_t now, tuned;

static void tune(void *ctx, uint32_t hz)
{
	(void)ctx;
	tuned = hz;
}

// On the cell for ms, with good and bad blocks a tick and the usage markers on the air
static void run(uint32_t ms, unsigned good, unsigned bad, uint32_t um)
{
	for (uint32_t t = 0; t < ms; t += 20) {
		now += 20;
		m.dl.valid = m.dl.sysinfo = true;
		m.dl.main_hz = tuned;
		m.dl.bursts++;
		m.dl.crc_good += good;
		m.dl.crc_bad += bad;
		m.dl.um_seen[0] |= um;
		tetra_rx_tick(&m, now, -80);
	}
	tetra_rx_view(&m, &v);
}

static void call(uint32_t ssi, uint8_t um, bool enc, uint32_t party)
{
	// D-SETUP, point to multipoint speech, clear or end-to-end encrypted (as tetraFollowTest)
	tetra_res_t r = { .ssi = ssi, .usage_marker = um, .addr_type = 6, .pdu = TETRA_D_SETUP, .service = enc ? 0x14 : 0x04,
			  .party = party, .timeslots = 4 };

	m.dl.on_res(m.dl.res_ctx, &r);
}

static void start(void)
{
	now = 5000;
	CHECK(tetra_rx_open(&m, 32000, 349, NULL, 0, tune, NULL), "open");
	tetra_rx_start(&m, 391012500, now);
	CHECK(tuned == 391012500, "tuned %u", tuned);
}

static void testCall(void)
{
	start();
	tetra_rx_view(&m, &v);
	CHECK(v.quality == 0xFF && !v.cell && !v.ssi, "empty at the start");
	run(2000, 3, 1, 0);
	CHECK(v.quality == 75, "quality %u", v.quality);
	CHECK(v.cell && v.rssi_dbm == -80 && v.hz == 391012500, "the cell");

	call(10201, 10, false, 1002003);
	run(400, 1, 0, 1u << 10);
	CHECK(v.playing && v.ssi == 10201 && v.party == 1002003, "playing %u from %u", v.ssi, v.party);
	CHECK(v.calls == 1 && !v.last_ssi, "one call, none before");
	CHECK(tetra_rx_group(&m, 0, &g) && g.ssi == 10201 && g.heard && g.party == 1002003, "in the list");
	run(20000, 1, 0, 0);
	CHECK(!v.playing && !v.ssi && v.last_ssi == 10201 && v.last_party == 1002003, "ended: the last one");

	call(10410, 11, true, 0);
	run(400, 1, 0, 1u << 11);
	CHECK(!v.playing && v.ssi == 10410 && v.enc, "encrypted: shown, not played");
	CHECK(tetra_rx_group(&m, 0, &g) && g.ssi == 10410 && g.enc, "the latest heard is first");
}

// With no filter a group is never "not marked": quiet for a moment, or data
static void testAll(void)
{
	tetra_res_t r = { .ssi = 12002, .usage_marker = 13, .addr_type = 6, .pdu = TETRA_D_SETUP, .service = 0x24, .timeslots = 4 };

	start();
	run(1000, 1, 0, 0);
	call(12001, 12, false, 0);
	run(400, 1, 0, 1u << 12);
	CHECK(v.playing && v.ssi == 12001 && !v.filter, "a new group is heard");
	run(1400, 1, 0, 0);
	CHECK(!v.playing && v.ssi == 12001 && v.held, "between two talkers");
	run(5000, 1, 0, 0);
	m.dl.on_res(m.dl.res_ctx, &r);
	run(400, 1, 0, 1u << 13);
	CHECK(!v.playing && v.ssi == 12002 && v.data && !v.held, "data");
	run(1400, 1, 0, 0);
	CHECK(!v.ssi, "gone: nothing to say");
}

static void testBefore(void)
{
	start();
	tetra_rx_mark(&m, 10201, true);
	tetra_rx_remember(&m, 12001, false);
	tetra_rx_remember(&m, 10201, false);
	tetra_rx_remember(&m, 0, false);
	CHECK(tetra_rx_group(&m, 0, &g) && g.ssi == 10201 && g.mark, "the marked one stays so");
	CHECK(tetra_rx_group(&m, 1, &g) && g.ssi == 12001 && !g.mark && !g.heard && !tetra_rx_group(&m, 2, &g), "remembered");
	tetra_rx_mark(&m, 12001, true);
	tetra_rx_mark(&m, 12001, false);
	CHECK(tetra_rx_group(&m, 1, &g) && g.ssi == 12001, "unmarked, still there");
	run(1000, 1, 0, 0);
	for (uint8_t i = 0; i < TETRA_HEARD_MAX; i++) {
		call(13000u + i, 12, false, 0);
		run(100, 1, 0, 1u << 12);
	}
	CHECK(tetra_rx_group(&m, 1, &g) && g.heard, "gives its place to new ones");
	for (uint8_t i = 0; tetra_rx_group(&m, i, &g); i++)
		CHECK(g.ssi != 12001, "gone at %u", i);
}

// A hole in the reception of a call: the screen goes on showing it; a longer one, or a call no longer wanted, ends it
static void testHole(void)
{
	start();
	run(1000, 1, 0, 0);
	call(12001, 12, false, 7);
	run(400, 1, 0, 1u << 12);
	uint32_t began = v.call_ms;

	for (unsigned i = 0; i < 40; i++) {
		run(20, 1, 0, 0);
		CHECK(v.playing && v.ssi == 12001 && v.party == 7, "blinks at %u", i);
	}
	run(200, 1, 0, 1u << 12);
	CHECK(v.playing && v.call_ms == began && !v.last_ssi, "the same call");
	run(1400, 1, 0, 0);
	CHECK(!v.playing && v.held && v.last_ssi == 12001, "over");
	run(200, 1, 0, 1u << 12);
	run(600, 1, 0, 0);
	CHECK(v.playing, "in the hole");
	tetra_rx_mark(&m, 1, true);
	tetra_rx_filter(&m, true);
	run(20, 1, 0, 0);
	CHECK(!v.playing && v.last_ssi == 12001, "filtered: at once");
	// Another call is there: it waits for the hole to be the end
	start();
	run(1000, 1, 0, 0);
	call(12001, 12, false, 0);
	run(400, 1, 0, 1u << 12);
	call(12002, 13, false, 0);
	run(600, 1, 0, 1u << 13);
	CHECK(v.playing && v.ssi == 12001, "not yet the other one");
	run(800, 1, 0, 1u << 13);
	CHECK(v.playing && v.ssi == 12002, "the other one");
	run(1000, 1, 1, 0);
	CHECK(v.quality < 100 && v.quality > 50, "quality halfway, %u", v.quality);
	run(10000, 0, 1, 0);
	CHECK(v.quality == 0, "and all the way down, %u", v.quality);
}

// Calls on several timeslots of the carrier at once, each with its pauses: the screen and the ear stay with one
static void testSeveral(void)
{
	for (unsigned marked = 0; marked < 2; marked++) {
		uint32_t rng = 1, um = 7u << 12, shown = 0;
		unsigned changes = 0;

		start();
		if (marked) {				// another group is wanted: none of these is heard
			tetra_rx_mark(&m, 1, true);
			tetra_rx_filter(&m, true);
		}
		run(1000, 1, 0, 0);
		for (unsigned i = 0; i < 3; i++)
			call(12001 + i, (uint8_t)(12 + i), false, 100 + i);
		// Each off the air 0.6 s now and then, for a minute
		for (unsigned t = 0; t < 100; t++) {
			rng = rng * 1103515245u + 12345u;
			um = 7u << 12;
			if (t % 2)
				um &= ~(1u << (12 + (rng >> 16) % 3));
			run(600, 1, 0, um);
			CHECK(v.playing == !marked, "%u: heard %u", t, v.playing);
			changes += shown && v.ssi != shown;
			shown = v.ssi;
		}
		CHECK(!changes, "%s: another call %u times", marked ? "not marked" : "heard", changes);
		// The one there goes: another takes its place, and keeps it when the first is back
		um = 7u << 12 & ~(1u << (shown - 12001 + 12));
		run(2000, 1, 0, um);
		CHECK(v.ssi && v.ssi != shown && v.playing == !marked, "the next one");
		shown = v.ssi;
		run(2000, 1, 0, 7u << 12);
		CHECK(v.ssi == shown, "and stays");
	}
}

static void testPrivate(void)
{
	tetra_res_t r = { .ssi = 5001, .usage_marker = 20, .addr_type = 6, .pdu = TETRA_D_SETUP, .party = 5002 };

	start();
	run(1000, 1, 0, 0);
	m.dl.on_res(m.dl.res_ctx, &r);
	run(400, 1, 0, 1u << 20);
	CHECK(v.individual && !v.playing && !v.ssi && !v.party, "a private call not heard: no numbers");
	tetra_rx_private(&m, true);
	run(400, 1, 0, 1u << 20);
	CHECK(v.private_calls && v.individual && v.playing && v.ssi == 5001 && v.party == 5002, "heard");
	CHECK(!tetra_rx_group(&m, 0, &g), "not in the list of groups");
	run(20000, 1, 0, 0);
	CHECK(!v.ssi && !v.last_ssi, "nor the last group");
}

static void testGroups(void)
{
	start();
	run(1000, 1, 0, 0);
	tetra_rx_filter(&m, true);
	tetra_rx_view(&m, &v);
	CHECK(!v.filter, "no filter without a mark");
	CHECK(tetra_rx_mark(&m, 10201, true) && !tetra_rx_mark(&m, 0, true), "mark");
	tetra_rx_filter(&m, true);
	call(12001, 12, false, 0);
	run(400, 1, 0, 1u << 12);
	CHECK(v.filter && v.marks == 1 && !v.playing && v.ssi == 12001 && !v.enc, "unmarked: shown, not played");
	CHECK(tetra_rx_group(&m, 0, &g) && g.ssi == 10201 && g.mark && !g.heard, "marked first, not heard yet");
	CHECK(tetra_rx_mark(&m, 12001, true), "mark the one talking");
	call(12001, 12, false, 0);
	run(400, 1, 0, 1u << 12);
	CHECK(v.playing && v.ssi == 12001, "now played");
	tetra_rx_mark(&m, 10201, false);
	CHECK(tetra_rx_group(&m, 1, &g) && g.ssi == 10201 && !g.mark, "typed and unmarked: still there");
	tetra_rx_forget(&m, 10201);
	CHECK(tetra_rx_group(&m, 0, &g) && g.ssi == 12001 && !tetra_rx_group(&m, 1, &g), "removed");
	tetra_rx_mark(&m, 12001, false);
	tetra_rx_view(&m, &v);
	CHECK(!v.filter && !v.marks, "the last mark gone: every group");

	// More groups than the list holds: the marked ones stay, the oldest of the rest go
	start();
	run(1000, 1, 0, 0);
	tetra_rx_mark(&m, 1, true);
	for (uint32_t i = 0; i < 60; i++) {
		call(1000 + i, (uint8_t)(10 + i % 4), false, 0);
		run(40, 1, 0, 0);
	}
	CHECK(tetra_rx_group(&m, 0, &g) && g.ssi == 1, "the mark stayed");
	CHECK(tetra_rx_group(&m, 1, &g) && g.ssi == 1059, "latest %u", g.ssi);
	CHECK(tetra_rx_group(&m, 31, &g) && g.ssi == 1029 && !tetra_rx_group(&m, 32, &g), "oldest %u", g.ssi);
	for (uint32_t i = 0; i < 31; i++)
		CHECK(tetra_rx_mark(&m, 5000 + i, true), "mark %u", i);
	CHECK(!tetra_rx_mark(&m, 6000, true), "full of marks");
}

int main(void)
{
	testCall();
	testHole();
	testSeveral();
	testPrivate();
	testAll();
	testBefore();
	testGroups();
	printf("%d checks, %d failed\n", checks, failures);
	return failures != 0;
}
