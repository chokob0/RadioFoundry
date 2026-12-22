// SPDX-License-Identifier: GPL-3.0-or-later
// TETRA scans and memories (core/tetra/tetra_scan.c, tetra_mem.c) against a made-up band
#include <stdio.h>
#include <string.h>
#include "tetra/tetra_scan.h"
#include "tetra/tetra_mem.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static tetra_rx_t m;
static tetra_scan_t s;
static uint32_t now, tuned, tuned_ms, visits;
static bool on = true;			// the networks are on the air

static void tune(void *ctx, uint32_t hz)
{
	(void)ctx;
	tuned = hz;
	tuned_ms = now;
	visits++;
}

// Carriers: level, the cell's main carrier (0: not TETRA)
static const struct { uint32_t hz; int dbm; uint32_t main; uint16_t mnc; } air[] = {
	{ 390525000, -57, 390725000, 112 }, { 390725000, -63, 390725000, 112 }, { 392100000, -80, 392100000, 112 },
	{ 393000000, -50, 0, 0 }, { 394000000, -108, 394000000, 7 }, { 461000000, -70, 461000000, 9 },
	{ 412512500, -60, 412512500, 21 },	// 12.5 kHz off the grid: heard weaker on the channels either side
};

static int level(void)
{
	for (unsigned i = 0; i < sizeof air / sizeof *air; i++) {
		uint32_t off = tuned > air[i].hz ? tuned - air[i].hz : air[i].hz - tuned;

		if (air[i].hz == tuned && (on || !air[i].main))
			return air[i].dbm;
		if (air[i].hz % 25000u && off <= 12500u && on)
			return air[i].dbm - (int)(off / 6250u) * 4;	// the receiver's filter takes part of it
	}
	return -112 + (int)(tuned / 25000u % 5u);
}

// The made-up band for ms, or until a phase
static uint32_t run(uint32_t ms, int until)
{
	uint32_t began = now;

	while (now - began < ms && s.phase != until) {
		now += 20;
		for (unsigned i = 0; i < sizeof air / sizeof *air; i++)
			if (!m.direct && on && air[i].hz == tuned && air[i].main && s.phase != TETRA_SCAN_LEVELS) {
				m.dl.bursts++;
				m.dl.crc_good++;	// a cell that decodes: none good for 6 s is a cell lost (tetra_follow)
				if (now - tuned_ms > 900) {
					m.dl.valid = true;
					m.dl.mcc = 213;
					m.dl.mnc = air[i].mnc;
				}
				if (now - tuned_ms > 1200) {
					m.dl.sysinfo = true;
					m.dl.main_hz = air[i].main;
				}
			}
		tetra_scan_tick(&s, &m, now, (int16_t)level());
	}
	return now - began;
}

static void test_cells(void)
{
	uint32_t ms;

	memset(&s, 0, sizeof s);
	CHECK(tetra_scan_set_band(&s, 390000000, 395000000), "a band");
	tetra_scan_cells(&s, &m, now);
	ms = run(120000, TETRA_SCAN_DONE);
	CHECK(s.phase == TETRA_SCAN_DONE && s.percent == 100, "done: %u %u%%", s.phase, s.percent);
	CHECK(s.found_n == 2, "cells: %u", s.found_n);
	CHECK(s.found[0].hz == 390725000 && s.found[0].mcc == 213 && s.found[0].mnc == 112, "by its main carrier, once");
	CHECK(s.found[0].dbm == -57 && s.found[1].hz == 392100000, "the strongest first");
	CHECK(ms < 25000, "%u ms", ms);
	CHECK(!tetra_scan_set_band(&s, 390000000, 400025000) && s.lo == 0, "too wide");
	CHECK(tetra_scan_set_band(&s, 390000000, 400000000), "10 MHz fits");
	CHECK(tetra_scan_set_band(&s, 391000000, 391500000), "an empty one");
	tetra_scan_cells(&s, &m, now);
	ms = run(20000, TETRA_SCAN_DONE);
	CHECK(s.phase == TETRA_SCAN_DONE && s.found_n == 0 && ms < 6000, "nothing: %u, %u ms", s.found_n, ms);
	CHECK(tetra_scan_set_band(&s, 393000000, 393000000), "one channel");
	tetra_scan_cells(&s, &m, now);
	run(20000, TETRA_SCAN_DONE);
	CHECK(s.phase == TETRA_SCAN_DONE && s.found_n == 0, "not a network");
}

static void test_search(void)
{
	uint32_t ms;

	memset(&s, 0, sizeof s);
	tetra_scan_set_band(&s, 390000000, 395000000);
	s.again = true;
	tetra_scan_search(&s, &m, now);
	CHECK(s.phase == TETRA_SCAN_LEVELS, "none known: the band");
	run(60000, TETRA_SCAN_OFF);
	CHECK(s.phase == TETRA_SCAN_OFF && tuned == 390525000, "on the strongest cell: %u %u", s.phase, tuned);
	run(12000, -1);
	CHECK(m.follow.state == TETRA_CAMPED && tuned == 390725000, "moves to its main carrier: %u", tuned);
	CHECK(s.known[0] == 390725000 && s.known[1] == 0, "and keeps it");
	on = false;			// out of cover
	ms = run(60000, TETRA_SCAN_LEVELS);
	CHECK(s.phase == TETRA_SCAN_LEVELS && ms < 20000, "lost: the band again: %u, %u ms", s.phase, ms);
	run(60000, -1);
	CHECK(s.phase != TETRA_SCAN_OFF && s.phase != TETRA_SCAN_DONE, "goes on looking");
	on = true;
	run(60000, TETRA_SCAN_OFF);
	CHECK(s.phase == TETRA_SCAN_OFF, "back");
	s.known[0] = 392100000;
	s.known[1] = 390725000;
	tetra_scan_search(&s, &m, now);
	ms = run(5000, TETRA_SCAN_OFF);
	CHECK(s.phase == TETRA_SCAN_OFF && tuned == 392100000 && ms < 1500, "a known one first, at once: %u", ms);
	run(8000, -1);
	CHECK(s.known[0] == 392100000 && s.known[1] == 390725000, "in the order used");
	s.again = false;
	on = false;
	run(60000, -1);
	CHECK(s.phase == TETRA_SCAN_OFF && tuned == 392100000, "not asked to: stays there");
	s.again = s.stay = true;	// tuned by hand where there is nothing
	run(60000, -1);
	CHECK(s.phase == TETRA_SCAN_OFF && tuned == 392100000, "by hand: it stays");
	on = true;
	run(60000, -1);
	CHECK(m.follow.state == TETRA_CAMPED && !s.stay, "a cell there: from now on as any other: %u", m.follow.state);
	on = false;
	run(60000, TETRA_SCAN_LEVELS);
	CHECK(s.phase == TETRA_SCAN_LEVELS, "lost: looks again");
	on = true;
	// The band changed: a cell known from the old one is not tried (a user moved from 380-390 MHz to 420 MHz)
	memset(&s, 0, sizeof s);
	s.known[0] = 392100000;
	tetra_scan_set_band(&s, 390000000, 391000000);
	s.again = true;
	tetra_scan_search(&s, &m, now);
	CHECK(s.phase == TETRA_SCAN_LEVELS && tuned != 392100000, "another band: not its known cell: %u %u", s.phase, tuned);
	run(60000, TETRA_SCAN_OFF);
	run(12000, -1);
	CHECK(tuned == 390725000 && s.known[0] == 390725000 && s.known[1] == 392100000, "this band's cell: %u", tuned);
	memset(&s, 0, sizeof s);
	tetra_scan_search(&s, &m, now);
	CHECK(s.phase == TETRA_SCAN_OFF, "no band, none known");
}

// Every band, one after another (Band: All)
static void test_bands(void)
{
	uint32_t ms;
	uint8_t last = 0;
	bool ordered = true;

	memset(&s, 0, sizeof s);
	CHECK(!tetra_scan_set_bands(&s, 0), "no band");
	CHECK(tetra_scan_set_bands(&s, 1u << 6 | 1u << 4 | 1u << 5), "380-385 (an uplink), 420-430 and 460-470 MHz");
	s.again = true;
	tetra_scan_search(&s, &m, now);
	CHECK(s.phase == TETRA_SCAN_LEVELS && s.lo == 420000000, "the first band first, past the uplink: %u", s.lo);
	ms = 0;
	while (ms < 120000 && s.phase != TETRA_SCAN_OFF) {
		ms += run(500, TETRA_SCAN_OFF);
		ordered = ordered && s.percent >= last;
		last = s.percent;
	}
	CHECK(s.phase == TETRA_SCAN_OFF && tuned == 461000000 && s.lo == 460000000, "nothing in the first: the next: %u", tuned);
	CHECK(ordered, "the percentage only goes up");
	run(12000, -1);
	CHECK(s.known[0] == 461000000, "kept: %u", s.known[0]);
	// A cell known in a band of the mask other than the first is tried at once
	s.known[1] = 0;
	tetra_scan_search(&s, &m, now);
	ms = run(5000, TETRA_SCAN_OFF);
	CHECK(s.phase == TETRA_SCAN_OFF && tuned == 461000000 && ms < 1500, "known, of any band: %u ms", ms);
	// The list goes through every band
	CHECK(tetra_scan_set_bands(&s, 1u << 0 | 1u << 5), "390-395 and 460-470 MHz");
	tetra_scan_cells(&s, &m, now);
	ms = run(200000, TETRA_SCAN_DONE);
	CHECK(s.phase == TETRA_SCAN_DONE && s.found_n == 3, "cells of both bands: %u, %u ms", s.found_n, ms);
	CHECK(s.found_n == 3 && s.found[0].hz == 390725000 && s.found[1].hz == 461000000 && s.found[2].hz == 392100000,
	      "the strongest first: %u %u", s.found[0].hz, s.found[1].hz);
	// Out of cover everywhere: round and round, the known one again each time round
	on = false;
	CHECK(tetra_scan_set_bands(&s, 1u << 4 | 1u << 5), "two bands");
	tetra_scan_search(&s, &m, now);
	run(150000, -1);
	CHECK(s.phase != TETRA_SCAN_OFF && s.phase != TETRA_SCAN_DONE, "goes on looking");
	on = true;
	run(150000, TETRA_SCAN_OFF);
	CHECK(s.phase == TETRA_SCAN_OFF && tuned == 461000000, "and finds it back: %u", tuned);
	tetra_scan_set_band(&s, 390000000, 395000000);
	CHECK(s.bands == 0, "one band again");
	// Uplinks only: a network search goes through them all the same
	CHECK(tetra_scan_set_bands(&s, 1u << 6), "an uplink");
	tetra_scan_search(&s, &m, now);
	CHECK(s.lo == 380000000, "searched: %u", s.lo);
	tetra_scan_stop(&s);
	// The order the user goes through them: by frequency, All after the last, the first after All
	{
		uint8_t b = TETRA_BAND_ALL, seen = 0;
		uint32_t lo = 0;
		bool up = true;

		for (unsigned k = 0; k <= TETRA_BANDS; k++) {
			b = tetra_band_after(b);
			if (b == TETRA_BAND_ALL)
				break;
			up = up && tetra_bands[b].lo_hz >= lo;
			lo = tetra_bands[b].lo_hz;
			seen++;
		}
		CHECK(seen == TETRA_BANDS && up && b == TETRA_BAND_ALL, "every band once, by frequency: %u", seen);
		CHECK(tetra_bands[tetra_band_after(TETRA_BAND_ALL)].lo_hz == 380000000, "the first after All");
	}
}

// A carrier off the 25 kHz grid: found on the offset the fine search measures
static void test_offset(void)
{
	uint32_t ms;

	memset(&s, 0, sizeof s);
	tetra_scan_set_band(&s, 412000000, 413000000);
	tetra_scan_search(&s, &m, now);
	ms = run(60000, TETRA_SCAN_OFF);
	CHECK(s.phase == TETRA_SCAN_OFF && tuned == 412512500, "on the carrier 12.5 kHz off: %u, %u ms", tuned, ms);
	tetra_scan_cells(&s, &m, now);
	run(60000, TETRA_SCAN_DONE);
	CHECK(s.found_n == 1 && s.found[0].hz == 412512500 && s.found[0].dbm == -60, "listed once, its level: %u %d",
	      s.found_n ? s.found[0].hz : 0, s.found_n ? s.found[0].dbm : 0);
}

static void test_direct(void)
{
	static const uint32_t hz[3] = { 433450000, 433500000, 433550000 };
	uint32_t ms;

	memset(&s, 0, sizeof s);
	CHECK(!tetra_scan_direct(&s, &m, hz, 0, now), "no channel and no band");
	CHECK(tetra_scan_direct(&s, &m, hz, 3, now), "starts");
	visits = 0;
	run(6000, -1);
	CHECK(visits >= 20 && s.phase == TETRA_SCAN_ROUND, "round the list: %u", visits);
	while (tuned != hz[1])
		run(20, -1);
	m.d.dmo.in_call = m.d.dmo.talking = true;
	run(3000, -1);
	CHECK(s.phase == TETRA_SCAN_HOLD && s.hz == hz[1] && tuned == hz[1], "stays on a call");
	m.d.dmo.in_call = m.d.dmo.talking = false;
	run(3500, -1);
	CHECK(tuned == hz[1], "waits for the answer");
	visits = 0;
	run(1000, -1);
	CHECK(s.phase == TETRA_SCAN_ROUND && visits > 0, "goes on");
	while (tuned != hz[2])
		run(20, -1);
	m.d.dmo.in_call = true;
	run(100, -1);
	tetra_scan_skip(&s, &m, now);
	CHECK(s.phase == TETRA_SCAN_ROUND && tuned == hz[0], "skips a call");
	CHECK(tetra_scan_direct(&s, &m, hz, 1, now), "one channel");
	visits = 0;
	run(2000, -1);
	CHECK(visits == 0 && tuned == hz[0], "isn't tuned again and again");
	// A band: a network's carrier is left out, a call is found
	CHECK(tetra_scan_set_band(&s, 392000000, 394000000) && tetra_scan_direct(&s, &m, NULL, 0, now), "a band");
	for (ms = 0; ms < 60000 && s.level[(392100000 - 392000000) / 25000] != -128; ms += 20) {
		if (s.tried && tuned == 392100000)
			m.d.dmo.networks++;
		run(20, -1);
	}
	CHECK(ms < 60000, "a network's carrier is left out");
	for (ms = 0; ms < 60000 && s.phase != TETRA_SCAN_HOLD; ms += 20) {
		if (s.tried && tuned == 393000000)
			m.d.dmo.in_call = true;
		run(20, -1);
	}
	CHECK(s.phase == TETRA_SCAN_HOLD && tuned == 393000000 && ms < 30000, "a call there: %u ms", ms);
	tetra_scan_skip(&s, &m, now);
	CHECK(s.phase == TETRA_SCAN_ROUND && tuned != 393000000, "goes on");
	m.d.dmo.in_call = false;
	// Every band: each twice round (the levels, then the strong channels), then the next
	CHECK(tetra_scan_set_bands(&s, 1u << 0 | 1u << 3) && tetra_scan_direct(&s, &m, NULL, 0, now), "two bands");
	CHECK(s.lo == 390000000, "the first");
	for (ms = 0; ms < 200000 && s.phase != TETRA_SCAN_HOLD; ms += 20) {
		if (s.tried && tuned == 393000000)
			m.d.dmo.in_call = true;
		run(20, -1);
	}
	CHECK(s.phase == TETRA_SCAN_HOLD && tuned == 393000000 && s.lo == 390000000, "a call in the first: %u ms", ms);
	m.d.dmo.in_call = false;
	for (ms = 0; ms < 200000 && s.lo != 410000000; ms += 20)
		run(20, -1);
	CHECK(s.lo == 410000000 && tuned >= 410000000 && tuned <= 420000000, "then the next: %u ms", ms);
	for (ms = 0; ms < 200000 && s.lo != 390000000; ms += 20)
		run(20, -1);
	CHECK(s.lo == 390000000, "and round to the first: %u ms", ms);
}

static void test_mem(void)
{
	tetra_mem_t a = { .name = "Doce letras!", .hz = 390725000, .filter = true, .private_calls = true, .n = 32 }, b;
	uint8_t r[TETRA_MEM_REC];
	int n;

	for (unsigned i = 0; i < 32; i++)
		a.group[i] = 0xFFFFFFu - i;
	n = tetra_mem_encode(&a, r);
	CHECK(n == TETRA_MEM_REC && tetra_mem_decode(r, n, &b) && !memcmp(&a, &b, sizeof a), "a full one");
	CHECK(!tetra_mem_decode(r, n - 1, &b), "cut short");
	a = (tetra_mem_t){ .name = "DMO", .hz = 433500000, .direct = true, .filter = true };
	n = tetra_mem_encode(&a, r);
	CHECK(tetra_mem_decode(r, n, &b) && b.direct && !b.filter && !strcmp(b.name, "DMO"), "no groups, no filter");
	r[0] = 9;
	CHECK(!tetra_mem_decode(r, n, &b), "another version");
	CHECK(!tetra_mem_decode(r, -1, &b), "absent");
}

int main(void)
{
	now = 5000;
	CHECK(tetra_rx_open(&m, 32000, 349, NULL, 0, tune, NULL), "open");
	test_cells();
	test_search();
	test_bands();
	test_offset();
	test_direct();
	test_mem();
	printf("tetraScanTest: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
