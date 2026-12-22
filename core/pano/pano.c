// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// RF panorama (pano.h)
#include <string.h>
#include "pano.h"

const uint32_t pano_steps[PANO_SPANS] = { 2500u, 5000u, 12500u, 25000u, 50000u, 100000u };

bool pano_init(pano_t *p, void *mem, size_t len)
{
	size_t n = len / PANO_BINS;

	memset(p, 0, sizeof *p);
	if (mem == NULL || n == 0)
		return false;
	p->rows = mem;
	p->rows_max = (uint8_t)(n < PANO_ROWS_MAX ? n : PANO_ROWS_MAX);
	return true;
}

void pano_set(pano_t *p, uint32_t center_hz, uint8_t span)
{
	p->center_hz = center_hz;
	p->span = span < PANO_SPANS ? span : (uint8_t)(PANO_SPANS - 1u);
	p->head = p->count = p->bin = 0;
	p->tuned = false;
	memset(p->cur, 0, sizeof p->cur);
}

uint32_t pano_bin_hz(const pano_t *p, unsigned bin)
{
	int64_t hz = (int64_t)p->center_hz + ((int64_t)bin - (int64_t)(PANO_BINS / 2u)) * (int64_t)pano_steps[p->span];

	return hz > 0 && hz < 0xFFFFFFFFll ? (uint32_t)hz : 0;
}

static uint8_t level(int16_t dbm)
{
	int v = dbm - PANO_DBM_MIN + 1;

	return (uint8_t)(v < 1 ? 1 : v > 255 ? 255 : v);
}

// The next bin; a sweep done becomes the newest row
static void next(pano_t *p)
{
	if (++p->bin < PANO_BINS)
		return;
	p->bin = 0;
	memcpy(p->rows + (size_t)p->head * PANO_BINS, p->cur, PANO_BINS);
	p->head = (uint8_t)((p->head + 1u) % p->rows_max);
	if (p->count < p->rows_max)
		p->count++;
	p->seq++;
}

uint32_t pano_tick(pano_t *p, int16_t rssi_dbm, bool (*in_band)(uint32_t hz))
{
	if (p->rows == NULL)
		return 0;
	if (p->tuned) {
		p->cur[p->bin] = level(rssi_dbm);
		p->tuned = false;
		next(p);
	}
	for (unsigned k = 0; k < PANO_BINS; k++) {
		uint32_t hz = pano_bin_hz(p, p->bin);

		if (hz && (in_band == NULL || in_band(hz))) {
			p->tuned = true;
			return hz;
		}
		p->cur[p->bin] = 0;	// out of the radio's bands
		next(p);
	}
	return 0;
}

const uint8_t *pano_row(const pano_t *p, unsigned age)
{
	if (p->rows == NULL || age >= p->count)
		return NULL;
	return p->rows + (size_t)((p->head + p->rows_max - 1u - age) % p->rows_max) * PANO_BINS;
}
