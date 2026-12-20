// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// 9600 bit/s two-level FSK receive on discriminator samples (docs/spec/data9600.md): AX.25 packet (G3RUH: NRZI and
// the 1 + x^12 + x^17 scrambler) and AIS (ITU-R M.1371: GMSK, NRZI, no scrambler). Both end in HDLC frames with the
// same FCS (core/aprs/hdlc.h).
//
// The tap must be flat from near DC to about 5 kHz, so a voice-band tap of 8 kHz can't feed it. The receive filter is
// only worked out at each bit's center and edge: two 16-tap sums a bit, so the cost hardly depends on the tap's rate.
// Both ways up decode: NRZI and the scrambler don't care which level is high. Integer only. No RTOS, no board.
#ifndef RFOUNDRY_FSK9600_H
#define RFOUNDRY_FSK9600_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "aprs/hdlc.h"

#define FSK9600_BAUD		9600u
#define FSK9600_RATE_MIN	24000u
#define FSK9600_RATE_MAX	48000u
#define FSK9600_TAPS		16u
#define FSK9600_PHASES		16u
#define FSK9600_HIST		32u	// samples kept, a power of two
#define FSK9600_WIN		24u	// bits the slicing level is found over: under AIS's lead-in of 32

typedef enum { FSK9600_PACKET, FSK9600_AIS } fsk9600_kind_t;

// A frame whose FCS checks, without the FCS. ctx as given to fsk9600_init
typedef void (*fsk9600_frame_fn)(const uint8_t *frame, size_t n, void *ctx);

typedef struct {
	fsk9600_kind_t kind;
	int16_t taps[FSK9600_PHASES][FSK9600_TAPS];	// the receive filter at the tap's rate, Q15
	int16_t hist[FSK9600_HIST];
	uint32_t n;			// samples taken
	uint32_t half;			// half a bit in samples, Q16
	uint32_t wait;			// samples from now to the next half-bit point, Q16
	bool edge;			// the next point is an edge (else a center)
	int32_t center, mid;		// the filter at the last center, and at the edge after it
	int32_t dc;			// the slicing level
	int32_t win[FSK9600_WIN];	// the last centers
	uint32_t scr;			// the descrambler's last 17 bits
	hdlc_dec_t hdlc;
	fsk9600_frame_fn fn;
	void *ctx;
	uint32_t bits, frames;		// counters
} fsk9600_t;

// False when the rate is out of range
bool fsk9600_init(fsk9600_t *d, fsk9600_kind_t kind, uint32_t rate_hz, fsk9600_frame_fn fn, void *ctx);
void fsk9600_rx(fsk9600_t *d, const int16_t *s, size_t n);

#endif
