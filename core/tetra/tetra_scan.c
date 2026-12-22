// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// Searches and scans with the TETRA receiver (tetra_scan.h)
#include <string.h>
#include "tetra_scan.h"

#define NOTHING		(-128)		// level[]: tried, not worth it, or (direct mode) a network's
#define SETTLE_MS	80u		// the tuning on its way to the radio task, its settling, and a level read after it
#define ABOVE_DB	8		// a channel worth a try is this far above the band's floor
#define BURSTS_MS	500u		// a network's carrier sends all the time: no burst by now, it isn't one
#define TRY_MS		2500u		// a BSCH comes every second at least, SYSINFO as often
#define RETRY_MS	5000u		// after it was tuned; the follower gives up before
#define STEADY_MS	5000u		// a cell kept this long is a known one
#define PEAK_MS		70u		// direct mode: a talker sends every 57 ms
#define DWELL_MS	250u
#define LOOK_MS		800u		// ... and says who it is every 340 ms
#define HOLD_MS		4000u		// after the last of a call, for the answer

// A carrier sits on the 25 kHz grid or 6.25 or 12.5 kHz off it (the cell's offset, 21.4.4.1): a strong channel is
// measured there too, and the strongest is tried. Off by 6.25 kHz, the receiver may not lock
static const int16_t FINE[] = { 0, 6250, -6250, 12500, -12500 };
#define FINE_N		(sizeof FINE / sizeof FINE[0])

const tetra_band_t tetra_bands[TETRA_BANDS] = {
	{ 390000000u, 395000000u, false }, { 395000000u, 400000000u, false }, { 390000000u, 400000000u, false },
	{ 410000000u, 420000000u, true }, { 420000000u, 430000000u, false }, { 460000000u, 470000000u, false },
	{ 380000000u, 385000000u, true }, { 385000000u, 390000000u, true }, { 380000000u, 390000000u, true },
	{ 450000000u, 460000000u, true }, { 870000000u, 876000000u, true }, { 915000000u, 921000000u, false },
};

uint8_t tetra_band_after(uint8_t i)
{
	uint8_t best = TETRA_BAND_ALL;

	for (uint8_t k = 0; k < TETRA_BANDS; k++) {
		const tetra_band_t *b = &tetra_bands[k];
		bool later = i >= TETRA_BANDS || b->lo_hz > tetra_bands[i].lo_hz ||
			     (b->lo_hz == tetra_bands[i].lo_hz && b->hi_hz > tetra_bands[i].hi_hz);

		if (later && (best == TETRA_BAND_ALL || b->lo_hz < tetra_bands[best].lo_hz ||
			      (b->lo_hz == tetra_bands[best].lo_hz && b->hi_hz < tetra_bands[best].hi_hz)))
			best = k;
	}
	return best;		// after All (i past the bands): the first
}

// Bands, one after another --------------------------------------------------------------------------------------------

static void band_to(tetra_scan_t *s, uint8_t i)
{
	s->band_at = i;
	s->lo = tetra_bands[i].lo_hz;
	s->hi = tetra_bands[i].hi_hz;
	s->n = (uint16_t)((s->hi - s->lo) / TETRA_SCAN_STEP_HZ + 1u);
}

// To the next band of the mask: false when that went round to the first again
static bool band_next(tetra_scan_t *s)
{
	for (unsigned k = 1; k <= TETRA_BANDS; k++) {
		uint8_t i = (uint8_t)((s->band_at + k) % TETRA_BANDS);

		if (s->use & 1u << i) {
			bool round = i <= s->band_at;

			band_to(s, i);
			s->band_k = round ? 0 : (uint8_t)(s->band_k + 1u);
			return !round;
		}
	}
	return false;
}

// A band's fresh start: nothing measured
static void band_fresh(tetra_scan_t *s, int8_t level)
{
	s->at = s->strong = s->tried = 0;
	s->levels_done = false;
	memset(s->level, level, sizeof s->level);
}

// How far, of every band this time round
static uint8_t pct(const tetra_scan_t *s, unsigned p)
{
	unsigned n = 0;

	for (unsigned i = 0; i < TETRA_BANDS; i++)
		n += (s->use >> i) & 1u;
	return (uint8_t)(n > 1u ? (s->band_k * 100u + p) / n : p);
}

static void tuned(tetra_scan_t *s, uint32_t hz, uint32_t now)
{
	s->hz = hz;
	s->since = now;
	s->peak = NOTHING;
}

static void measure(tetra_scan_t *s, tetra_rx_t *m, uint32_t now)
{
	tuned(s, s->lo + s->at * TETRA_SCAN_STEP_HZ, now);
	m->follow.tune(m->follow.ctx, s->hz);
}

static int8_t clip(int dbm) { return (int8_t)(dbm < -127 ? -127 : dbm > 0 ? 0 : dbm); }

// The band's floor: the level a quarter of the channels are under
static int floor_of(const tetra_scan_t *s)
{
	uint16_t count[129] = { 0 };
	unsigned sum = 0, n = 0;

	for (unsigned i = 0; i < s->n; i++)
		if (s->level[i] != NOTHING) {
			count[-s->level[i]]++;
			n++;
		}
	for (int l = 127; l > 0; l--) {
		sum += count[l];
		if (sum && sum * 4u >= n)
			return -l;
	}
	return 0;
}

// A network -----------------------------------------------------------------------------------------------------------

static void try_on(tetra_scan_t *s, tetra_rx_t *m, uint32_t hz, uint32_t now)
{
	s->phase = TETRA_SCAN_TRYING;
	tuned(s, hz, now);
	tetra_rx_start(m, hz, now);
	s->bursts = m->dl.bursts;
}

static void levels(tetra_scan_t *s, tetra_rx_t *m, uint32_t now)
{
	s->phase = TETRA_SCAN_LEVELS;
	s->levels_done = false;
	s->percent = pct(s, 0);
	s->at = s->strong = s->tried = 0;
	tetra_follow_stop(&m->follow);
	measure(s, m, now);
}

static void next(tetra_scan_t *s, tetra_rx_t *m, uint32_t now)
{
	int best = NOTHING;

	while (!s->listing && s->known_at < TETRA_SCAN_KNOWN) {
		uint32_t hz = s->known[s->known_at++];

		// A cell of another band (one used before the band was changed) is not this search's; with every band, any is
		if (hz && (!s->lo || s->bands || (hz >= s->lo && hz <= s->hi))) {
			try_on(s, m, hz, now);
			return;
		}
	}
	if (!s->levels_done && s->lo) {
		levels(s, m, now);
		return;
	}
	for (unsigned i = 0; i < s->n; i++)
		if (s->level[i] > best) {
			best = s->level[i];
			s->at = (uint16_t)i;
		}
	if (best != NOTHING) {
		s->level[s->at] = NOTHING;
		s->dbm = (int16_t)best;
		s->percent = pct(s, 50u + s->tried * 50u / s->strong);
		s->tried++;
		s->fine = 1;			// offset 0 is measured already
		s->fine_best = 0;
		s->fine_dbm = (int16_t)best;
		tuned(s, s->lo + s->at * TETRA_SCAN_STEP_HZ + FINE[1], now);
		m->follow.tune(m->follow.ctx, s->hz);
		s->phase = TETRA_SCAN_LEVELS;
		return;
	}
	if (s->listing && s->bands && band_next(s)) {
		band_fresh(s, NOTHING);		// the next band's cells are listed too
		levels(s, m, now);
		return;
	}
	if (s->listing) {
		tetra_follow_stop(&m->follow);
		s->phase = TETRA_SCAN_DONE;
		s->percent = 100;
		return;
	}
	if (s->bands) {				// nothing in this band: the next, and the known ones again once round
		s->known_at = band_next(s) ? TETRA_SCAN_KNOWN : 0;
		band_fresh(s, NOTHING);
		next(s, m, now);
		return;
	}
	s->known_at = 0;			// nothing yet: again, from the known ones
	if (s->lo)
		levels(s, m, now);
	else if (s->known[0])
		next(s, m, now);
	else
		s->phase = TETRA_SCAN_OFF;
}

static void found(tetra_scan_t *s, const tetra_rx_t *m)
{
	const tetra_dl_t *d = &m->dl;
	tetra_scan_cell_t c = { .hz = d->sysinfo && d->main_hz ? d->main_hz : s->hz, .mcc = d->mcc, .mnc = d->mnc,
				.la = d->la, .dbm = (int8_t)s->dbm, .cc = d->cc, .air_enc = (d->services & 2u) != 0 };
	uint32_t i = (c.hz - s->lo + TETRA_SCAN_STEP_HZ / 2u) / TETRA_SCAN_STEP_HZ;
	unsigned at = 0;

	if (c.hz >= s->lo && i < s->n && s->level[i] != NOTHING) {
		s->level[i] = NOTHING;		// its main carrier says the same
		s->tried++;
	}
	for (unsigned k = 0; k < s->found_n; k++)
		if (s->found[k].hz == c.hz)
			return;
	while (at < s->found_n && s->found[at].dbm >= c.dbm)
		at++;
	if (at >= TETRA_SCAN_FOUND)
		return;
	if (s->found_n < TETRA_SCAN_FOUND)
		s->found_n++;
	memmove(&s->found[at + 1], &s->found[at], (s->found_n - at - 1u) * sizeof c);
	s->found[at] = c;
}

// The strong channels only: well above the floor, and not the skirt of a stronger one next to it
static void sift(tetra_scan_t *s)
{
	int least = floor_of(s) + ABOVE_DB, before = NOTHING;

	for (unsigned i = 0; i < s->n; i++) {
		int l = s->level[i], after = i + 1u < s->n ? s->level[i + 1u] : NOTHING;

		if (l < least || l < before || l <= after)
			s->level[i] = NOTHING;
		else
			s->strong++;
		before = l;
	}
	s->levels_done = true;
}

// The offsets of the strong channel at s->at, one level each; then it is tried on the strongest
static void tick_fine(tetra_scan_t *s, tetra_rx_t *m, uint32_t now, int16_t dbm)
{
	uint32_t hz = s->lo + s->at * TETRA_SCAN_STEP_HZ;

	if (dbm > s->fine_dbm) {
		s->fine_dbm = dbm;
		s->fine_best = s->fine;
	}
	if (++s->fine < FINE_N) {
		tuned(s, hz + FINE[s->fine], now);
		m->follow.tune(m->follow.ctx, s->hz);
		return;
	}
	s->fine = 0;
	s->dbm = s->fine_dbm;
	try_on(s, m, (uint32_t)((int32_t)hz + FINE[s->fine_best]), now);
}

static void tick_levels(tetra_scan_t *s, tetra_rx_t *m, uint32_t now, int16_t dbm)
{
	if (now - s->since < SETTLE_MS)
		return;
	if (s->fine) {
		tick_fine(s, m, now, dbm);
		return;
	}
	s->level[s->at] = clip(dbm);
	if (++s->at < s->n) {
		s->percent = pct(s, s->at * 50u / s->n);
		measure(s, m, now);
		return;
	}
	sift(s);
	next(s, m, now);
}

static void tick_trying(tetra_scan_t *s, tetra_rx_t *m, uint32_t now)
{
	const tetra_dl_t *d = &m->dl;
	uint32_t in = now - s->since;

	if (!s->listing && d->valid) {
		s->phase = TETRA_SCAN_OFF;	// on a cell: the receiver moves by itself from here
		s->percent = 100;
		s->steady = now;
		return;
	}
	// A good BSCH says whose cell it is, SYSINFO a little later its main carrier
	if (d->valid && (d->sysinfo || in >= TRY_MS))
		found(s, m);
	else if (in < TRY_MS && (in < BURSTS_MS || d->bursts != s->bursts))
		return;
	next(s, m, now);
}

// On a cell, or somewhere the user put the receiver
static void tick_camped(tetra_scan_t *s, tetra_rx_t *m, uint32_t now)
{
	const tetra_follow_t *f = &m->follow;
	unsigned k = 0;

	s->hz = f->hz;
	if (f->state == TETRA_LOST && s->again && !s->stay) {
		tetra_scan_search(s, m, now);
		return;
	}
	if (f->state == TETRA_LOST) {		// no search: it goes on listening there
		s->steady = now;
		if (now - f->since > RETRY_MS && f->hz)
			tetra_rx_start(m, f->cell_hz ? f->cell_hz : f->hz, now);
		return;
	}
	if (f->state != TETRA_CAMPED || !m->dl.sysinfo || f->cell_hz != f->hz) {
		if (f->state != TETRA_FOLLOWING && f->state != TETRA_MEASURING)
			s->steady = now;
		return;
	}
	if (now - s->steady < STEADY_MS)
		return;
	s->stay = false;
	if (s->known[0] == f->cell_hz)
		return;
	while (k < TETRA_SCAN_KNOWN - 1u && s->known[k] != f->cell_hz)
		k++;
	memmove(&s->known[1], &s->known[0], k * sizeof s->known[0]);
	s->known[0] = f->cell_hz;
}

// Direct mode --------------------------------------------------------------------------------------------------------

static void listen(tetra_scan_t *s, tetra_rx_t *m, uint32_t hz, uint32_t now)
{
	s->phase = TETRA_SCAN_ROUND;
	tuned(s, hz, now);
	(void)tetra_rx_start_direct(m, hz, now);
}

// The band: levels only, the receiver listens where there is one
static void step(tetra_scan_t *s, tetra_rx_t *m, uint32_t now)
{
	s->phase = TETRA_SCAN_ROUND;
	if (!s->band) {
		s->at = (uint16_t)((s->at + 1u) % s->n);
		listen(s, m, s->list[s->at], now);
		return;
	}
	for (unsigned i = 0; i < s->n; i++) {
		if (++s->at >= s->n && s->bands && s->levels_done) {
			(void)band_next(s);	// this band twice round: the next, measured anew
			band_fresh(s, -127);
		} else if (s->at >= s->n) {
			s->at = 0;
			s->dbm = (int16_t)floor_of(s);
			s->levels_done = true;
		}
		if (s->level[s->at] != NOTHING)
			break;
	}
	s->percent = pct(s, s->at * 100u / s->n);
	s->tried = 0;				// only measured so far
	measure(s, m, now);
}

static void tick_direct(tetra_scan_t *s, tetra_rx_t *m, uint32_t now, int16_t dbm)
{
	uint32_t in = now - s->since;

	if (m->d.dmo.in_call || m->d.dmo.talking) {
		s->phase = TETRA_SCAN_HOLD;
		s->quiet = now;
		return;
	}
	if (s->phase == TETRA_SCAN_HOLD) {
		if (now - s->quiet >= HOLD_MS && (s->band || s->n > 1u))
			step(s, m, now);
		return;
	}
	if (s->band && !s->tried) {
		if (in >= SETTLE_MS && dbm > s->peak)
			s->peak = dbm;
		if (in < SETTLE_MS + PEAK_MS)
			return;
		if (s->levels_done && s->peak >= s->dbm + ABOVE_DB) {
			listen(s, m, s->hz, now);
			s->tried = 1;
			return;
		}
		s->level[s->at] = clip(s->peak);
		step(s, m, now);
		return;
	}
	if (m->d.network) {
		if (s->band)
			s->level[s->at] = NOTHING;	// always on the air: left out from now on
	} else if (in < (s->band ? LOOK_MS : DWELL_MS) || (in < LOOK_MS && m->d.burst.locked)) {
		return;
	}
	if (s->band || s->n > 1u)		// else nowhere else to go
		step(s, m, now);
}

// The owner's calls ----------------------------------------------------------------------------------------------------

bool tetra_scan_set_band(tetra_scan_t *s, uint32_t lo_hz, uint32_t hi_hz)
{
	bool ok = lo_hz && hi_hz >= lo_hz && (hi_hz - lo_hz) / TETRA_SCAN_STEP_HZ < TETRA_SCAN_CHANS;

	s->lo = ok ? lo_hz : 0;
	s->hi = ok ? hi_hz : 0;
	s->bands = 0;
	return ok;
}

bool tetra_scan_set_bands(tetra_scan_t *s, uint16_t mask)
{
	s->bands = (uint16_t)(mask & ((1u << TETRA_BANDS) - 1u));
	s->lo = s->hi = 0;
	return s->bands != 0;		// begin puts it on the first
}

static void begin(tetra_scan_t *s, bool direct)
{
	uint16_t net = 0;

	for (unsigned i = 0; i < TETRA_BANDS; i++)
		if (!tetra_bands[i].up)
			net |= (uint16_t)(1u << i);
	s->use = direct || !(s->bands & net) ? s->bands : (uint16_t)(s->bands & net);	// only uplinks: those
	s->band_k = 0;
	if (s->use) {
		s->band_at = TETRA_BANDS - 1u;	// the first of the mask, from the top
		(void)band_next(s);
		s->band_k = 0;
	}
	s->n = s->lo ? (uint16_t)((s->hi - s->lo) / TETRA_SCAN_STEP_HZ + 1u) : 0;
	s->at = s->strong = s->tried = 0;
	s->levels_done = s->listing = s->band = s->stay = false;
	s->fine = 0;
	s->known_at = 0;
	s->percent = 0;
	memset(s->level, NOTHING, sizeof s->level);
}

void tetra_scan_search(tetra_scan_t *s, tetra_rx_t *m, uint32_t now_ms)
{
	begin(s, false);
	next(s, m, now_ms);
}

void tetra_scan_cells(tetra_scan_t *s, tetra_rx_t *m, uint32_t now_ms)
{
	begin(s, false);
	s->listing = true;
	s->found_n = 0;
	tetra_rx_start(m, s->lo ? s->lo : m->follow.hz, now_ms);	// the network's side of the receiver
	next(s, m, now_ms);
}

bool tetra_scan_direct(tetra_scan_t *s, tetra_rx_t *m, const uint32_t *hz, uint8_t n, uint32_t now_ms)
{
	begin(s, true);
	s->phase = TETRA_SCAN_OFF;
	if (n > TETRA_SCAN_LIST || (n == 0 && s->lo == 0) ||
	    !tetra_rx_start_direct(m, n ? hz[0] : s->lo, now_ms))
		return false;
	s->phase = TETRA_SCAN_ROUND;
	if (n) {
		memcpy(s->list, hz, n * sizeof *hz);
		s->n = n;
		tuned(s, hz[0], now_ms);
	} else {
		s->band = true;
		memset(s->level, -127, sizeof s->level);
		measure(s, m, now_ms);
	}
	return true;
}

void tetra_scan_skip(tetra_scan_t *s, tetra_rx_t *m, uint32_t now_ms)
{
	if (s->phase == TETRA_SCAN_HOLD && (s->band || s->n > 1u)) {
		(void)tetra_rx_start_direct(m, s->hz, now_ms);	// the call forgotten
		step(s, m, now_ms);
	}
}

void tetra_scan_stop(tetra_scan_t *s)
{
	s->phase = TETRA_SCAN_OFF;
	s->percent = 0;
}

void tetra_scan_tick(tetra_scan_t *s, tetra_rx_t *m, uint32_t now_ms, int16_t rssi_dbm)
{
	switch (s->phase) {
	case TETRA_SCAN_LEVELS:
		tick_levels(s, m, now_ms, rssi_dbm);
		return;
	case TETRA_SCAN_TRYING:			// not the receiver's: it would move to the main carrier on its own
		tick_trying(s, m, now_ms);
		return;
	case TETRA_SCAN_DONE:
		return;
	case TETRA_SCAN_ROUND:
	case TETRA_SCAN_HOLD:
		tetra_rx_tick(m, now_ms, rssi_dbm);
		tick_direct(s, m, now_ms, rssi_dbm);
		return;
	default:
		tetra_rx_tick(m, now_ms, rssi_dbm);
		if (!m->direct)
			tick_camped(s, m, now_ms);
		return;
	}
}
