// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// 9600 bit/s FSK receive (fsk9600.h)
#include "data9600/fsk9600.h"
#include <string.h>

#define ONE		65536u
#define DC_SHIFT	4	// a transition moves the slicing level 1/16 of its error, and the clock 1/16 of its own
#define HALF_TAPS	(FSK9600_TAPS / 2u)

// The receive filter's impulse response, one side, in steps of 1/16 of a bit: a raised cosine window over a 0.7 x
// 9600 Hz low pass, zero at 2 bits. Q15 of its peak (the taps are normalized to unit gain per phase)
#define PROTO_STEPS	16u	// per bit
#define PROTO_BITS	2u
static const int16_t proto[PROTO_STEPS * PROTO_BITS + 2u] = {
	32767, 32278, 30842, 28549, 25542, 22002, 18137, 14163, 10289, 6701, 3548, 937,
	-1074, -2477, -3304, -3628, -3543, -3160, -2592, -1942, -1301, -733, -281, 37,
	225, 301, 294, 237, 160, 88, 35, 7, 0, 0,
};

// The response at t samples from its middle, t in Q16, for a bit of spb samples (Q16)
static int32_t proto_at(uint32_t t, uint32_t spb)
{
	uint32_t x = (uint32_t)(((uint64_t)t * PROTO_STEPS * 256u) / spb);	// steps, Q8
	uint32_t i = x >> 8;

	if (i >= PROTO_STEPS * PROTO_BITS) {
		return 0;
	}
	return proto[i] + (((int32_t)proto[i + 1u] - proto[i]) * (int32_t)(x & 0xFFu)) / 256;
}

bool fsk9600_init(fsk9600_t *d, fsk9600_kind_t kind, uint32_t rate_hz, fsk9600_frame_fn fn, void *ctx)
{
	memset(d, 0, sizeof(*d));
	if (rate_hz < FSK9600_RATE_MIN || rate_hz > FSK9600_RATE_MAX) {
		return false;
	}
	uint32_t spb = (uint32_t)(((uint64_t)rate_hz << 16) / FSK9600_BAUD);

	d->kind = kind;
	d->half = spb / 2u;
	d->wait = spb;
	d->fn = fn;
	d->ctx = ctx;
	hdlc_dec_init(&d->hdlc);
	// Phase p: the point is p/16 of a sample after tap HALF_TAPS - 1 (the taps run oldest to newest)
	for (uint32_t p = 0; p < FSK9600_PHASES; p++) {
		int32_t v[FSK9600_TAPS], sum = 0;
		for (uint32_t k = 0; k < FSK9600_TAPS; k++) {
			int32_t t = ((int32_t)k - (int32_t)(HALF_TAPS - 1u)) * (int32_t)ONE
				    - (int32_t)(p * (ONE / FSK9600_PHASES));
			v[k] = proto_at((uint32_t)(t < 0 ? -t : t), spb);
			sum += v[k];
		}
		for (uint32_t k = 0; k < FSK9600_TAPS; k++) {
			d->taps[p][k] = (int16_t)((int64_t)v[k] * 32767 / sum);
		}
	}
	return true;
}

// The filtered input at frac (Q16) of a sample after sample number d->n - 1 - HALF_TAPS
static int32_t point(const fsk9600_t *d, uint32_t frac)
{
	const int16_t *h = d->taps[frac / (ONE / FSK9600_PHASES)];
	int64_t acc = 0;

	for (uint32_t k = 0; k < FSK9600_TAPS; k++) {
		acc += (int32_t)h[k] * d->hist[(d->n - FSK9600_TAPS + k) % FSK9600_HIST];
	}
	return (int32_t)(acc >> 15);
}

static void bit_in(fsk9600_t *d, bool level)
{
	d->bits++;
	if (d->kind == FSK9600_PACKET) {
		// Self-synchronizing: each bit out is the line bit with those 12 and 17 before it
		bool b = level ^ (((d->scr >> 11) ^ (d->scr >> 16)) & 1u);
		d->scr = (d->scr << 1) | (uint32_t)level;
		level = b;
	}
	size_t n = hdlc_dec_bit(&d->hdlc, level);
	if (n != 0) {
		d->frames++;
		if (d->fn != NULL) {
			d->fn(d->hdlc.buf, n, d->ctx);
		}
	}
}

// The slicing level's jump: the middle of the last FSK9600_WIN centers once it is far (3/8 of their half span) from the
// level in use. Noise before a burst swings several times the signal and would leave the level outside it, where no
// transition corrects it; the window forgets the noise within a burst's lead-in
static void level_jump(fsk9600_t *d, int32_t v)
{
	int32_t hi = v, lo = v;

	d->win[d->bits % FSK9600_WIN] = v;
	for (uint32_t i = 0; i < FSK9600_WIN; i++) {
		hi = d->win[i] > hi ? d->win[i] : hi;
		lo = d->win[i] < lo ? d->win[i] : lo;
	}
	int32_t off = (hi + lo) / 2 - d->dc, lim = (hi - lo) / 2 * 3 / 8;
	if (off > lim || off < -lim) {
		d->dc += off;
	}
}

// A bit's center: decide it, and move the clock by where the transition before it crossed the slicing level
static void center_in(fsk9600_t *d, int32_t v)
{
	level_jump(d, v);
	int32_t dc = d->dc;
	bool now = v >= dc, was = d->center >= dc;

	if (now != was) {
		// The level follows the middle of the two sides of a transition: runs of equal bits don't pull it
		d->dc += ((v + d->center) / 2 - dc) / (1 << DC_SHIFT);
		// Past the level at the edge already: the clock is late. A full swing off is taken as half a bit
		int32_t e = (int32_t)(((int64_t)(d->mid - dc) * (int32_t)ONE) / (v - d->center));	// + late, - early
		if (e > (int32_t)ONE / 2) {
			e = ONE / 2;
		} else if (e < -(int32_t)ONE / 2) {
			e = -(int32_t)ONE / 2;
		}
		d->wait = (uint32_t)((int32_t)d->wait - (int32_t)(((int64_t)e * d->half) / (int32_t)(ONE << DC_SHIFT)));
	}
	d->center = v;
	bit_in(d, now);
}

void fsk9600_rx(fsk9600_t *d, const int16_t *s, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		d->hist[d->n % FSK9600_HIST] = s[i];
		d->n++;
		while (d->wait < ONE) {
			uint32_t frac = d->wait;

			d->wait += d->half;
			int32_t v = point(d, frac);
			if (d->edge) {
				d->mid = v;
			} else {
				center_in(d, v);
			}
			d->edge = !d->edge;
		}
		d->wait -= ONE;
	}
}
