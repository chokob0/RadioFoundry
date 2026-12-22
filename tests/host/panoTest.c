// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The RF panorama's sweep (core/pano/pano.c) against a made-up band: a carrier, a band edge
#include <stdio.h>
#include <string.h>
#include "pano/pano.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t carrier_hz, edge_hz, tuned, tunes;

static bool in_band(uint32_t hz) { return hz < edge_hz; }

// The radio: the level of what was tuned, a carrier there 60 dB over the noise
static int16_t rssi(void) { return tuned == carrier_hz ? -60 : -120; }

static void sweep(pano_t *p, unsigned ticks)
{
	for (unsigned i = 0; i < ticks; i++) {
		uint32_t hz = pano_tick(p, rssi(), in_band);

		if (hz) {
			tuned = hz;
			tunes++;
		}
	}
}

int main(void)
{
	static uint8_t mem[PANO_BINS * 10 + 5];
	pano_t p;

	CHECK(!pano_init(&p, mem, PANO_BINS - 1), "less than a row");
	CHECK(pano_init(&p, mem, sizeof mem) && p.rows_max == 10, "rows %u", p.rows_max);
	edge_hz = 0xFFFFFFFFu;
	carrier_hz = 145512500u;
	pano_set(&p, 145500000u, 2);		// 12.5 kHz a bin
	CHECK(pano_bin_hz(&p, PANO_BINS / 2) == 145500000u && pano_bin_hz(&p, 0) == 145500000u - 32u * 12500u,
	      "bins %u %u", (unsigned)pano_bin_hz(&p, 0), (unsigned)pano_bin_hz(&p, PANO_BINS / 2));
	CHECK(pano_row(&p, 0) == NULL, "no row yet");
	sweep(&p, PANO_BINS);
	CHECK(p.seq == 0 && p.bin == PANO_BINS - 1, "one tick a bin: bin %u", p.bin);
	sweep(&p, 1);
	CHECK(p.seq == 1 && tunes == PANO_BINS + 1, "a row a sweep: %u tunes", (unsigned)tunes);
	{
		const uint8_t *r = pano_row(&p, 0);

		CHECK(r && pano_dbm(r[PANO_BINS / 2 + 1]) == -60 && pano_dbm(r[PANO_BINS / 2]) == -120 &&
		      pano_dbm(r[0]) == -120, "the carrier in its bin");
	}
	sweep(&p, PANO_BINS * 12);
	CHECK(p.count == 10 && p.seq == 13, "the history holds 10: %u, seq %u", p.count, (unsigned)p.seq);
	CHECK(pano_row(&p, 9) != NULL && pano_row(&p, 10) == NULL, "age past the history");
	// The band ends inside the span: those bins stay 0 and are never tuned
	pano_set(&p, 173950000u, 3);		// 25 kHz a bin, from 173.15 MHz
	edge_hz = 174000000u;
	tunes = 0;
	{
		uint32_t s0 = p.seq;

		sweep(&p, PANO_BINS * 3);
		CHECK(p.seq - s0 == PANO_BINS * 3 / 34, "out of band skipped in the same tick: %u rows", (unsigned)(p.seq - s0));
	}
	{
		const uint8_t *r = pano_row(&p, 0);
		unsigned zero = 0;

		for (unsigned i = 0; r && i < PANO_BINS; i++)
			zero += r[i] == 0;
		CHECK(r && zero == 30 && r[34] == 0 && r[33] != 0, "out of band: %u bins", zero);
		CHECK(tunes == PANO_BINS * 3, "a tune each tick: %u", (unsigned)tunes);
	}
	edge_hz = 0;
	CHECK(pano_tick(&p, -100, in_band) == 0, "nothing in band: nothing tuned");
	pano_set(&p, 1000u, 9);
	CHECK(p.span == PANO_SPANS - 1 && pano_bin_hz(&p, 0) == 0, "the widest span; below 0 Hz: none");
	printf("panoTest: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
