// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// Searches and scans with the TETRA receiver, as portapack-tetra's (docs/spec/tetra.md "Searching"). For networks: the
// cells used before, then the level of every channel of a band, and the strong ones tried, the strongest first. It stays
// on the first cell, which the receiver then follows to its neighbors, or lists them all. For direct mode: a list of
// channels or a band, round and round, staying where somebody talks. The owner calls tetra_scan_tick instead of
// tetra_rx_tick, whatever runs
#ifndef TETRA_SCAN_H
#define TETRA_SCAN_H

#include "tetra_rx.h"

#define TETRA_SCAN_CHANS	401	// 10 MHz every 25 kHz
#define TETRA_SCAN_STEP_HZ	25000u
#define TETRA_SCAN_FOUND	12
#define TETRA_SCAN_LIST		16
#define TETRA_SCAN_KNOWN	6

typedef enum {
	TETRA_SCAN_OFF,			// nothing: the receiver is where it was put
	TETRA_SCAN_LEVELS,		// measuring the band
	TETRA_SCAN_TRYING,		// on a channel: is it a network?
	TETRA_SCAN_DONE,		// listing: the band is through
	TETRA_SCAN_ROUND,		// direct mode: going round
	TETRA_SCAN_HOLD,		// direct mode: somebody talks here
} tetra_scan_phase_t;

typedef struct {
	uint32_t hz;			// the cell's main carrier (the one found, while the cell didn't say)
	uint16_t mcc, mnc, la;
	int8_t dbm;
	uint8_t cc;
	bool air_enc;
} tetra_scan_cell_t;

typedef struct {
	uint32_t lo, hi;		// the band; lo 0: none set. With bands, the one searched now
	uint16_t bands;			// tetra_bands[] to go through one after another (a bit each); 0: the one band
	bool again;			// network: search by itself when the cell is lost (else only when asked)
	bool stay;			// the owner tuned it: no search by itself before a cell was kept there
	uint32_t known[TETRA_SCAN_KNOWN];	// main carriers of the cells used, the latest first; 0 free. The owner keeps them
	// What it does now
	uint8_t phase;			// tetra_scan_phase_t
	uint8_t percent;
	uint8_t found_n;
	uint32_t hz;			// tuned now
	tetra_scan_cell_t found[TETRA_SCAN_FOUND];	// listing: the strongest first

	// Private from here on
	bool listing, levels_done, band;
	uint32_t since, bursts, quiet, steady;
	uint16_t n, at, strong, tried;
	uint8_t known_at, band_at, band_k;	// band_k: how many of the bands came before band_at this time round
	uint16_t use;			// of bands, those this search goes through (a network's: no uplink)
	uint8_t fine, fine_best;	// a strong channel's offsets measured, and the strongest (tetra_scan.c FINE)
	int16_t fine_dbm;
	int16_t dbm, peak;
	int8_t level[TETRA_SCAN_CHANS];
	uint32_t list[TETRA_SCAN_LIST];
} tetra_scan_t;

// The bands TETRA uses, for a choice (ETSI's pairs: the base stations send in the upper band of each). The first six as
// portapack-tetra's, the stored choice's numbers; the rest after them. An uplink holds the terminals' side of a network
// and direct mode channels, never a cell a search can find
typedef struct { uint32_t lo_hz, hi_hz; bool up; } tetra_band_t;
#define TETRA_BANDS		12
#define TETRA_BAND_ALL		TETRA_BANDS	// a choice after the bands: every one, one after another
extern const tetra_band_t tetra_bands[TETRA_BANDS];

// The band searched: false (and no band) when it has more than TETRA_SCAN_CHANS channels
bool tetra_scan_set_band(tetra_scan_t *s, uint32_t lo_hz, uint32_t hi_hz);
// The bands of tetra_bands[] with a bit in mask, searched one after another: a network search goes on to the next one
// while it finds nothing (the cells known first, whatever their band), a list goes through them all, a direct mode scan
// goes round each twice (the levels, then the strong channels). A network's search and list leave out the uplinks.
// False (and no band) with none
bool tetra_scan_set_bands(tetra_scan_t *s, uint16_t mask);
// The band after i in frequency order (the lowest first), TETRA_BAND_ALL after the last, the first after that
uint8_t tetra_band_after(uint8_t i);
// Network: the cells known, then the band, until one answers. An empty band is searched again and again
void tetra_scan_search(tetra_scan_t *s, tetra_rx_t *m, uint32_t now_ms);
// Network: the whole band, every cell listed
void tetra_scan_cells(tetra_scan_t *s, tetra_rx_t *m, uint32_t now_ms);
// Direct mode: the channels given, or the band with n 0. False where the receiver or the band can't
bool tetra_scan_direct(tetra_scan_t *s, tetra_rx_t *m, const uint32_t *hz, uint8_t n, uint32_t now_ms);
// Direct mode: leave the call it stays on
void tetra_scan_skip(tetra_scan_t *s, tetra_rx_t *m, uint32_t now_ms);
// Nothing more: the receiver stays on the channel it is on
void tetra_scan_stop(tetra_scan_t *s);
void tetra_scan_tick(tetra_scan_t *s, tetra_rx_t *m, uint32_t now_ms, int16_t rssi_dbm);

#endif
