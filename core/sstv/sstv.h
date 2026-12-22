// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// Copyright (c) 2026 the DM32-nxdn-p25 Signal Tools authors (the zero-crossing frequency estimator)
// SSTV receive (docs/spec/sstv.md): FM receive audio in, a small color picture out. The VIS header picks the mode;
// each line's sync pulse keeps the timing (and so the slant) in step. No RTOS, no radio, no heap: the caller gives the
// memory and feeds the samples.
#ifndef SSTV_H
#define SSTV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SSTV_W_MAX	160u	// picture width at most (the accumulators are this wide)
#define SSTV_CHANS	4u	// color components a line carries at most (PD: Y, R-Y, B-Y, Y)

typedef enum {
	SSTV_WAIT,	// listening for a VIS header
	SSTV_RX,	// a picture coming in
	SSTV_DONE,	// the last picture is complete (or ended early); listening again
} sstv_state_t;

typedef struct sstv_mode sstv_mode_t;

typedef struct {
	// Set by sstv_init
	uint32_t rate_hz;
	uint32_t us_q16;	// microseconds a sample, Q16
	uint8_t *img;		// w * h, RGB332
	uint16_t w, h;

	// Frequency estimator: interpolated same-polarity zero crossings
	uint32_t n;		// samples so far
	uint32_t xing[2];	// the last crossing of each polarity, Q8 samples
	uint32_t last_est;
	uint32_t per_min, per_max;	// the period range accepted (2700 to 900 Hz), Q8 samples
	int32_t dc;		// the audio's center, Q8
	int16_t prev;
	uint16_t hz;		// 0 = none credible
	uint8_t seen;

	// Clock: microseconds since sstv_init (Q16 fraction kept apart)
	uint32_t t_us;
	uint32_t t_frac;

	// VIS: 5 ms blocks
	uint32_t blk_sum, blk_start_us;
	uint16_t blk_n, blk_all;
	uint16_t lead;		// leader blocks seen in a row (1900 Hz)
	uint8_t vis_st, vis_blk, vis_bits;
	uint8_t gap, low;	// blocks off the leader tone while it lasts, those of them at 1200 Hz
	uint32_t edge_us;	// the leader's end: the start bit's start
	uint32_t last_lead_us;	// the last sample at the leader's tone
	uint32_t bit_sum[10];
	uint16_t bit_n[10];

	// Picture
	const sstv_mode_t *mode;
	uint8_t state;		// sstv_state_t
	uint8_t last_vis;	// the last VIS code heard (also an unknown one)
	bool odd_cb;		// Robot 36: this line carries B-Y (its separator high)
	bool have_even;		// Robot 36: the even line's Y and R-Y are kept
	uint16_t line;		// the line (PD: the line pair) being received
	uint16_t lost;		// lines in a row without their sync
	uint32_t line_start_us;
	uint32_t line_q8;	// the line's length, Q8 microseconds (tracks the sender's clock)
	int32_t sync_sum;	// sync tracking: sum of the offsets of the samples at 1200 Hz, microseconds
	uint16_t sync_n;
	bool sync_done;
	uint32_t sep_sum;
	uint16_t sep_n;
	uint32_t acc[SSTV_CHANS][SSTV_W_MAX];
	uint16_t cnt[SSTV_CHANS][SSTV_W_MAX];
	uint8_t y_even[SSTV_W_MAX], c_even[SSTV_W_MAX];
	uint32_t rows;		// picture rows written so far (all pictures): the UI redraws when it moves
	uint16_t pictures;	// pictures started
} sstv_t;

// rate_hz: the audio's sample rate (4000 to 16000). img: w * h bytes, w at most SSTV_W_MAX. False when it can't run
bool sstv_init(sstv_t *s, uint32_t rate_hz, uint8_t *img, uint16_t w, uint16_t h);
void sstv_feed(sstv_t *s, const int16_t *pcm, size_t n);
// Stop the picture (it stays) and listen for the next
void sstv_rearm(sstv_t *s);
// The mode's name ("" before the first), its lines (PD: lines, not pairs)
const char *sstv_mode_name(const sstv_t *s);
uint16_t sstv_mode_lines(const sstv_t *s);
// The lines received of the current picture
uint16_t sstv_lines_done(const sstv_t *s);
// The audio's frequency now (Hz, 0 = none)
static inline uint16_t sstv_audio_hz(const sstv_t *s) { return s->hz; }
// RGB332 to RGB565
static inline uint16_t sstv_rgb565(uint8_t c)
{
	uint16_t r = (uint16_t)((c >> 5) & 7u), g = (uint16_t)((c >> 2) & 7u), b = (uint16_t)(c & 3u);
	return (uint16_t)(((r * 31u / 7u) << 11) | ((g * 63u / 7u) << 5) | (b * 31u / 3u));
}

#endif
