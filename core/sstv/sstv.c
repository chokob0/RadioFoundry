// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// Copyright (c) 2026 the DM32-nxdn-p25 Signal Tools authors (the zero-crossing frequency estimator)
// SSTV receive (docs/spec/sstv.md). The frequency estimator follows sstv_freq.c of the DM32-nxdn-p25 firmware's
// Signal Tools experiments (GPL-3.0-or-later), there fixed at 8 kHz; the VIS and line decoding here are new.
#include "sstv/sstv.h"

#include <string.h>

enum { K_RGB, K_R36, K_R72, K_PD };
#define SEG_SEP		0xFFu	// Robot 36: the separator that says which color difference the line carries
#define SEGS_MAX	4u

typedef struct {
	uint32_t at, len;	// microseconds from the line's start
	uint8_t ch;
} seg_t;

struct sstv_mode {
	uint8_t vis, kind;
	uint16_t lines;		// picture lines (PD: two a scan)
	uint32_t line_us;	// a scan (PD: a pair of lines)
	uint32_t sync_at, sync_len;
	uint32_t lead_us;	// from the VIS's end to the first scan
	const char *name;
	seg_t seg[SEGS_MAX];
};

// Timings from the SSTV mode specifications (JL Barber, "Proposal for SSTV mode specifications", Dayton 2000).
// Channels: RGB modes 0 R, 1 G, 2 B; YCbCr modes 0 Y, 1 R-Y (Robot 36: the line's color difference), 2 B-Y, 3 the
// second Y (PD)
static const sstv_mode_t modes[] = {
	{ 8, K_R36, 240, 150000, 0, 9000, 0, "Robot 36",
	  { { 12000, 88000, 0 }, { 100000, 4500, SEG_SEP }, { 106000, 44000, 1 } } },
	{ 12, K_R72, 240, 300000, 0, 9000, 0, "Robot 72",
	  { { 12000, 138000, 0 }, { 156000, 69000, 1 }, { 231000, 69000, 2 } } },
	{ 44, K_RGB, 256, 446446, 0, 4862, 0, "Martin M1",
	  { { 5434, 146432, 1 }, { 152438, 146432, 2 }, { 299442, 146432, 0 } } },
	{ 40, K_RGB, 256, 226798, 0, 4862, 0, "Martin M2",
	  { { 5434, 73216, 1 }, { 79222, 73216, 2 }, { 153010, 73216, 0 } } },
	{ 60, K_RGB, 256, 428220, 279480, 9000, 9000, "Scottie S1",
	  { { 1500, 138240, 1 }, { 141240, 138240, 2 }, { 289980, 138240, 0 } } },
	{ 56, K_RGB, 256, 277692, 179128, 9000, 9000, "Scottie S2",
	  { { 1500, 88064, 1 }, { 91064, 88064, 2 }, { 189628, 88064, 0 } } },
	{ 76, K_RGB, 256, 1050300, 694200, 9000, 9000, "Scottie DX",
	  { { 1500, 345600, 1 }, { 348600, 345600, 2 }, { 704700, 345600, 0 } } },
	{ 99, K_PD, 256, 703040, 0, 20000, 0, "PD90",
	  { { 22080, 170240, 0 }, { 192320, 170240, 1 }, { 362560, 170240, 2 }, { 532800, 170240, 3 } } },
	{ 95, K_PD, 496, 508480, 0, 20000, 0, "PD120",
	  { { 22080, 121600, 0 }, { 143680, 121600, 1 }, { 265280, 121600, 2 }, { 386880, 121600, 3 } } },
	{ 96, K_PD, 496, 754240, 0, 20000, 0, "PD180",
	  { { 22080, 183040, 0 }, { 205120, 183040, 1 }, { 388160, 183040, 2 }, { 571200, 183040, 3 } } },
};

#define BLK_US		5000u	// VIS tone decisions
#define BIT_US		30000u
#define LEAD_MIN	30u	// blocks of leader before a start bit counts (150 ms of 300)
#define SYNC_WIN_US	3000	// a sync is looked for this far either side of where it should be, plus 0.5 % of the line
#define LOST_MAX	12u	// lines in a row without a sync end the picture

enum { V_LEAD, V_BITS };

static bool near_hz(uint32_t hz, uint32_t want, uint32_t tol) { return hz + tol >= want && hz <= want + tol; }

bool sstv_init(sstv_t *s, uint32_t rate_hz, uint8_t *img, uint16_t w, uint16_t h)
{
	if (s == NULL || img == NULL || rate_hz < 4000u || rate_hz > 16000u || w == 0 || w > SSTV_W_MAX || h == 0)
		return false;
	memset(s, 0, sizeof *s);
	s->rate_hz = rate_hz;
	s->us_q16 = (uint32_t)((1000000ull << 16) / rate_hz);
	s->per_min = rate_hz * 256u / 2700u;
	s->per_max = rate_hz * 256u / 900u;
	s->img = img;
	s->w = w;
	s->h = h;
	s->last_vis = 0xFFu;
	memset(img, 0, (size_t)w * h);
	return true;
}

// The audio's frequency at this sample: the last full period between two crossings of the same polarity
static uint16_t estimate(sstv_t *s, int16_t raw)
{
	// DC out first: a crossing is only one around the signal's own center
	s->dc += (((int32_t)raw << 8) - s->dc) >> 8;
	int32_t v = (int32_t)raw - (s->dc >> 8);
	int16_t x = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	uint32_t t = s->n++;

	if (t > 0 && ((s->prev < 0 && x >= 0) || (s->prev >= 0 && x < 0))) {
		unsigned edge = x >= 0;
		uint32_t mag = (uint32_t)(s->prev < 0 ? -(int32_t)s->prev : s->prev);
		uint32_t next = (uint32_t)(x < 0 ? -(int32_t)x : x);
		uint32_t at = ((t - 1u) << 8) + (mag + next ? mag * 256u / (mag + next) : 0u);
		unsigned mask = 1u << edge;

		if (s->seen & mask) {
			uint32_t period = at - s->xing[edge];

			if (period >= s->per_min && period <= s->per_max) {
				s->hz = (uint16_t)((s->rate_hz * 256u + period / 2u) / period);
				s->last_est = t;
			}
		}
		s->xing[edge] = at;
		s->seen |= (uint8_t)mask;
	}
	s->prev = x;
	if (t - s->last_est > s->rate_hz / 500u)	// 2 ms with no credible period
		s->hz = 0;
	return s->hz;
}

static const sstv_mode_t *mode_of(uint8_t vis)
{
	for (size_t i = 0; i < sizeof modes / sizeof modes[0]; i++)
		if (modes[i].vis == vis)
			return &modes[i];
	return NULL;
}

static uint16_t scans(const sstv_mode_t *m) { return m->kind == K_PD ? (uint16_t)(m->lines / 2u) : m->lines; }

static void line_clear(sstv_t *s)
{
	memset(s->acc, 0, sizeof s->acc);
	memset(s->cnt, 0, sizeof s->cnt);
	s->sep_sum = 0;
	s->sep_n = 0;
}

static void start_picture(sstv_t *s, const sstv_mode_t *m)
{
	s->mode = m;
	s->state = SSTV_RX;
	s->line = 0;
	s->lost = 0;
	s->have_even = false;
	s->line_start_us = s->edge_us + 10u * BIT_US + m->lead_us;
	s->line_q8 = m->line_us << 8;
	s->sync_sum = 0;
	s->sync_n = 0;
	s->sync_done = false;
	s->pictures++;
	line_clear(s);
	memset(s->img, 0, (size_t)s->w * s->h);
}

// The header's bits, each taken over its middle 20 ms: start, 7 data bits (LSB first, 1100 Hz a one), even parity,
// stop
static void vis_decide(sstv_t *s)
{
	uint16_t avg[10];

	for (unsigned k = 0; k < 10u; k++) {
		if (s->bit_n[k] < 8u)
			return;
		avg[k] = (uint16_t)(s->bit_sum[k] / s->bit_n[k]);
	}
	if (!near_hz(avg[0], 1200u, 60u) || !near_hz(avg[9], 1200u, 60u))
		return;
	uint8_t code = 0, ones = 0;
	for (unsigned k = 1; k <= 8u; k++) {
		if (!near_hz(avg[k], 1200u, 160u) || near_hz(avg[k], 1200u, 30u))
			return;	// neither 1100 nor 1300
		bool one = avg[k] < 1200u;

		ones = (uint8_t)(ones + one);
		if (k <= 7u && one)
			code |= (uint8_t)(1u << (k - 1u));
	}
	if (ones & 1u)
		return;
	s->last_vis = code;
	const sstv_mode_t *m = mode_of(code);
	if (m != NULL)
		start_picture(s, m);
}

static void vis_sample(sstv_t *s, uint16_t hz)
{
	if (near_hz(hz, 1900u, 100u))
		s->last_lead_us = s->t_us;
	if (s->vis_st == V_BITS) {
		uint32_t d = s->t_us - s->edge_us;
		uint32_t k = d / BIT_US, in = d % BIT_US;

		if (k >= 10u) {
			s->vis_st = V_LEAD;
			s->lead = 0;
			vis_decide(s);
			return;
		}
		if (in >= 5000u && in < 25000u && hz >= 1000u && hz <= 1400u) {
			s->bit_sum[k] += hz;
			s->bit_n[k]++;
		}
		return;
	}
	s->blk_all++;
	if (hz != 0) {
		s->blk_sum += hz;
		s->blk_n++;
	}
	if (s->t_us - s->blk_start_us < BLK_US)
		return;
	uint32_t avg = s->blk_n * 2u > s->blk_all ? s->blk_sum / s->blk_n : 0u;

	s->blk_start_us = s->t_us;
	s->blk_sum = 0;
	s->blk_n = 0;
	s->blk_all = 0;
	if (near_hz(avg, 1900u, 100u)) {
		if (s->lead < 200u)
			s->lead++;
		s->gap = 0;
		s->low = 0;
	} else if (s->lead >= LEAD_MIN && s->gap < 6u) {
		// Off the leader: the 10 ms break between the two leaders (at most two blocks of 1200 Hz, with the blocks
		// either side mixed), or the 30 ms start bit (six)
		s->gap++;
		if (near_hz(avg, 1200u, 150u) && ++s->low >= 3u) {
			s->vis_st = V_BITS;
			s->edge_us = s->last_lead_us;
			memset(s->bit_sum, 0, sizeof s->bit_sum);
			memset(s->bit_n, 0, sizeof s->bit_n);
		}
	} else {
		s->lead = 0;
		s->gap = 0;
		s->low = 0;
	}
}

static uint8_t level(const sstv_t *s, unsigned ch, unsigned x)
{
	// A pixel no estimate fell in takes its left neighbor's
	while (s->cnt[ch][x] == 0 && x > 0)
		x--;
	if (s->cnt[ch][x] == 0)
		return 0;
	uint32_t hz = s->acc[ch][x] / s->cnt[ch][x];
	return hz <= 1500u ? 0u : hz >= 2300u ? 255u : (uint8_t)((hz - 1500u) * 255u / 800u);
}

static uint8_t clamp8(int32_t v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

static const uint8_t bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

static void put(sstv_t *s, uint16_t src_line, unsigned x, uint8_t r, uint8_t g, uint8_t b)
{
	unsigned y = (unsigned)src_line * s->h / s->mode->lines;

	if (y >= s->h)
		return;
	// Ordered dither into 3-3-2 bits: a photo keeps its shades in 256 colors
	int32_t d = bayer[y & 3u][x & 3u];
	int32_t r3 = ((int32_t)r * 7 + (d * 255) / 16) / 255, g3 = ((int32_t)g * 7 + (d * 255) / 16) / 255;
	int32_t b2 = ((int32_t)b * 3 + (d * 255) / 16) / 255;

	r3 = r3 > 7 ? 7 : r3;
	g3 = g3 > 7 ? 7 : g3;
	b2 = b2 > 3 ? 3 : b2;
	s->img[y * s->w + x] = (uint8_t)((r3 << 5) | (g3 << 2) | b2);
}

static void put_ycc(sstv_t *s, uint16_t src_line, unsigned x, uint8_t y, uint8_t cr, uint8_t cb)
{
	int32_t r = (int32_t)cr - 128, b = (int32_t)cb - 128;

	put(s, src_line, x, clamp8(y + (359 * r) / 256), clamp8(y - (88 * b + 183 * r) / 256),
	    clamp8(y + (454 * b) / 256));
}

static void line_end(sstv_t *s)
{
	const sstv_mode_t *m = s->mode;
	uint16_t l = s->line;

	for (unsigned x = 0; x < s->w; x++) {
		switch (m->kind) {
		case K_RGB:
			put(s, l, x, level(s, 0, x), level(s, 1, x), level(s, 2, x));
			break;
		case K_R72:
			put_ycc(s, l, x, level(s, 0, x), level(s, 1, x), level(s, 2, x));
			break;
		case K_PD:
			put_ycc(s, (uint16_t)(l * 2u), x, level(s, 0, x), level(s, 1, x), level(s, 2, x));
			put_ycc(s, (uint16_t)(l * 2u + 1u), x, level(s, 3, x), level(s, 1, x), level(s, 2, x));
			break;
		default:
			break;
		}
	}
	if (m->kind == K_R36) {
		// The separator says which color difference came: high B-Y (the odd line), low R-Y (the even one). Out of a
		// pair, the line's own number decides
		bool cb = s->sep_n > 4u ? s->sep_sum / s->sep_n > 1900u : (l & 1u) != 0;

		if (!cb) {
			for (unsigned x = 0; x < s->w; x++) {
				s->y_even[x] = level(s, 0, x);
				s->c_even[x] = level(s, 1, x);
			}
			s->have_even = true;
		} else if (s->have_even) {
			for (unsigned x = 0; x < s->w; x++) {
				uint8_t cbv = level(s, 1, x);

				put_ycc(s, (uint16_t)(l > 0 ? l - 1u : 0u), x, s->y_even[x], s->c_even[x], cbv);
				put_ycc(s, l, x, level(s, 0, x), s->c_even[x], cbv);
			}
			s->have_even = false;
		}
	}
	s->rows++;
	line_clear(s);
	s->line++;
	s->sync_done = false;
	if (s->line >= scans(m))
		s->state = SSTV_DONE;
}

// The sync pulse's samples at 1200 Hz, around where it should be: their mean against the pulse's middle is how far
// the line is off. Half of that moves the line, an eighth its length (the sender's clock)
static void sync_track(sstv_t *s, int32_t pos, uint16_t hz)
{
	const sstv_mode_t *m = s->mode;
	int32_t line_us = (int32_t)(s->line_q8 >> 8);
	int32_t d = pos - (int32_t)m->sync_at, win = SYNC_WIN_US + (int32_t)(m->line_us / 200u);

	if (d > line_us / 2)
		d -= line_us;
	if (d >= -win && d < (int32_t)m->sync_len + win && hz >= 1050u && hz <= 1350u) {
		s->sync_sum += d;
		s->sync_n++;
	}
	if (s->sync_done || d <= (int32_t)m->sync_len + win)
		return;
	s->sync_done = true;
	uint32_t want = (uint32_t)((uint64_t)m->sync_len * s->rate_hz / 1000000u);

	if (s->sync_n * 2u >= want) {
		int32_t err = s->sync_sum / (int32_t)s->sync_n - (int32_t)m->sync_len / 2;

		err = err > win ? win : err < -win ? -win : err;
		s->line_start_us += (uint32_t)(err / 2);
		int64_t q8 = (int64_t)s->line_q8 + (int64_t)err * 32;
		int64_t nom = (int64_t)m->line_us << 8, lim = nom / 100;	// the sender's clock within 1 %

		s->line_q8 = (uint32_t)(q8 > nom + lim ? nom + lim : q8 < nom - lim ? nom - lim : q8);
		s->lost = 0;
	} else if (++s->lost >= LOST_MAX) {
		s->state = SSTV_DONE;
	}
	s->sync_sum = 0;
	s->sync_n = 0;
}

static void picture_sample(sstv_t *s, uint16_t hz)
{
	const sstv_mode_t *m = s->mode;
	int32_t pos = (int32_t)(s->t_us - s->line_start_us);
	uint32_t line_us = s->line_q8 >> 8;

	if (pos >= (int32_t)line_us) {
		line_end(s);
		s->line_start_us += line_us;
		pos -= (int32_t)line_us;
		if (s->state != SSTV_RX)
			return;
	}
	sync_track(s, pos, hz);
	if (pos < 0 || hz == 0)
		return;
	for (unsigned i = 0; i < SEGS_MAX && m->seg[i].len != 0; i++) {
		const seg_t *g = &m->seg[i];
		uint32_t in = (uint32_t)pos - g->at;

		if ((uint32_t)pos < g->at || in >= g->len)
			continue;
		if (g->ch == SEG_SEP) {
			s->sep_sum += hz;
			s->sep_n++;
		} else {
			unsigned x = in * s->w / g->len;

			s->acc[g->ch][x] += hz;
			s->cnt[g->ch][x]++;
		}
		break;
	}
}

void sstv_feed(sstv_t *s, const int16_t *pcm, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		uint16_t hz = estimate(s, pcm[i]);

		s->t_frac += s->us_q16;
		s->t_us += s->t_frac >> 16;
		s->t_frac &= 0xFFFFu;
		if (s->state == SSTV_RX)
			picture_sample(s, hz);
		else
			vis_sample(s, hz);
	}
}

void sstv_rearm(sstv_t *s)
{
	if (s->state == SSTV_RX)
		s->state = SSTV_DONE;
	s->vis_st = V_LEAD;
	s->lead = 0;
	s->gap = 0;
	s->low = 0;
}

const char *sstv_mode_name(const sstv_t *s) { return s->mode != NULL ? s->mode->name : ""; }

uint16_t sstv_mode_lines(const sstv_t *s) { return s->mode != NULL ? s->mode->lines : 0u; }

uint16_t sstv_lines_done(const sstv_t *s)
{
	if (s->mode == NULL)
		return 0;
	return s->mode->kind == K_PD ? (uint16_t)(s->line * 2u) : s->line;
}
