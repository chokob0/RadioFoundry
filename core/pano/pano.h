// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// RF panorama (docs/spec/panorama.md): the channel receiver swept over PANO_BINS frequencies around a center, one level
// a bin, a row each sweep, the last rows kept as a waterfall. No RTOS and no radio here: the owner tunes the frequency
// pano_tick asks for and gives it the level read one poll later.
#ifndef PANO_H
#define PANO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PANO_BINS	64u
#define PANO_SPANS	6u		// pano_steps
#define PANO_ROWS_MAX	96u
#define PANO_DBM_MIN	(-150)		// level 1; 0 is a bin out of the radio's bands

extern const uint32_t pano_steps[PANO_SPANS];	// Hz between bins, narrowest span first

typedef struct {
	uint32_t center_hz;
	uint8_t span;			// pano_steps index
	uint8_t rows_max;		// rows the history holds
	uint8_t head;			// where the next row goes
	uint8_t count;			// rows held (up to rows_max)
	uint8_t bin;			// being measured
	bool tuned;			// bin's frequency was asked for: the next tick reads its level
	uint32_t seq;			// rows done
	uint8_t *rows;			// rows_max x PANO_BINS levels, the owner's memory
	uint8_t cur[PANO_BINS];		// the sweep under way
} pano_t;

// The history in mem (len bytes); false when not one row fits
bool pano_init(pano_t *p, void *mem, size_t len);
// A new center or span: the history starts again. span past the last: the widest
void pano_set(pano_t *p, uint32_t center_hz, uint8_t span);
uint32_t pano_bin_hz(const pano_t *p, unsigned bin);
// Each poll, the level read since the frequency it asked for last was tuned. Returns the frequency to tune now
// (0: none of the bins is in a band the radio receives)
uint32_t pano_tick(pano_t *p, int16_t rssi_dbm, bool (*in_band)(uint32_t hz));
// A row of the waterfall, age 0 the newest; NULL past those held
const uint8_t *pano_row(const pano_t *p, unsigned age);
// A level as dBm (0, out of band: PANO_DBM_MIN - 1)
static inline int16_t pano_dbm(uint8_t level) { return (int16_t)(PANO_DBM_MIN - 1 + level); }

#endif
