// SPDX-License-Identifier: GPL-3.0-or-later
// TETRA system follower (tetra_follow.h)
#include <stddef.h>
#include <string.h>
#include "tetra_follow.h"

#define SHOWN_MS	400u		// traffic bursts of a call come every 57 ms: gone from this carrier
#define SEEN_MS		1200u		// ... for the screen, that shouldn't blink at each hole in the reception
#define CALL_MS		3000u		// a call is over this long after its marker last showed
#define FOLLOW_MAX_MS	900000u		// back to the control carrier now and then, whatever the call does
#define LEFT_MS		8000u		// a call just left is not followed again at once
#define SETUP_MS	30000u		// a private call rings this long before it has a channel
#define TRY_MS		3000u		// a cell sends a BSCH at least every second
#define LOST_MS		6000u		// no bursts: the cell is gone
#define MEASURE_MS	100u		// the receiver's settling and a level
#define WINDOW_MS	1000u		// the blocks' error share is judged over this
#define WEAK_MIN	6u		// about three bad windows
#define WEAK_MAX	12u
#define SCAN_WEAK_MS	20000u		// between two measurements: weak, poor, and in a good cell
#define SCAN_POOR_MS	10000u
#define SCAN_GOOD_MS	180000u
#define FUTILE_MAX	4u		// 10 or 20 s doubled up to this many times, never past SCAN_GOOD_MS: a weak cell with
					// no better one around was measured every 10 s, deaf a moment each time
#define FUTILE_DB	10		// the cell this much weaker (indoors it swings 15 dB within a call) than at the last measurement: the wait starts again
#define MAIN_RETRY_MS	60000u		// on another carrier of the cell, its main one (the calls are announced there) tried again
#define HANG_MS		10000u		// a call heard is still on this long after its last turn: no measurement in its pauses
#define SPEECH_MIN	10u		// speech frames in a window to judge it (a call gives 36 a second)
#define SPEECH_SCAN_MS	10000u		// bad speech in a call: between two measurements (doubled by futile ones)
#define FAILING_MIN	2u		// during a call the neighbors are measured only when the cell is being lost: windows
					// in a row without a good block (a few good ones, 13 % for 3 s indoors, come and go
					// within a call; none at all for 2 s is the cell going)
#define FAILING_SCAN_MS	3000u		// ... and then again this often, whatever the measurements before found

static void go(tetra_follow_t *f, uint32_t hz, tetra_follow_state_t state, bool same_cell)
{
	f->hz = hz;
	f->state = state;
	f->since = f->now;
	f->play_um = 0;
	for (unsigned i = 0; i < TETRA_CALLS_MAX; i++)
		f->call[i].live = false;
	tetra_dl_retune(f->dl, same_cell);
	f->dl->hz = hz;
	f->bursts = f->dl->bursts;
	f->good = f->dl->crc_good;
	f->bad = f->dl->crc_bad;
	f->burst_ms = f->win_ms = f->now;
	f->weak = 0;
	f->poor = false;
	if (!same_cell)
		f->failing = 0;		// another cell's: counted anew (a measurement and its return keep it)
	f->tune(f->ctx, hz);
}

void tetra_follow_init(tetra_follow_t *f, tetra_dl_t *dl, void (*tune)(void *ctx, uint32_t hz), void *ctx)
{
	memset(f, 0, sizeof *f);
	f->dl = dl;
	f->tune = tune;
	f->ctx = ctx;
	f->state = TETRA_LOST;
	f->roam = true;
}

void tetra_follow_stop(tetra_follow_t *f)
{
	f->state = TETRA_LOST;
	f->play_um = f->follow_um = 0;
	memset(f->call, 0, sizeof f->call);
}

void tetra_follow_start(tetra_follow_t *f, uint32_t hz, uint32_t now_ms)
{
	f->futile = 0;
	f->avg_dbm = 0;
	f->now = f->scan_ms = now_ms;
	f->cell_hz = hz;
	f->bad_main = f->left_ssi = 0;
	memset(f->call, 0, sizeof f->call);
	f->cand[0] = hz;
	f->cand_n = 1;
	f->cand_at = 0;
	go(f, hz, TETRA_TRYING, false);
}

static bool wanted(const tetra_follow_t *f, uint32_t ssi)
{
	for (unsigned i = 0; i < f->groups_n; i++)
		if (f->groups[i] == ssi)
			return true;
	return f->groups_n == 0;
}

static bool member(const tetra_follow_t *f, uint32_t ssi)
{
	for (unsigned i = 0; ssi && i < TETRA_MEMBERS_MAX; i++)
		if (f->member[i] == ssi)
			return true;
	return false;
}

// Who talks in a group to hear: kept only to tell a private call between the groups' radios
void tetra_follow_learn(tetra_follow_t *f, const tetra_call_t *c)
{
	if (!f->groups_n || c->individual || c->data || !c->party || !wanted(f, c->ssi) || member(f, c->party))
		return;
	f->member[f->member_at] = c->party;
	f->member_at = (uint8_t)((f->member_at + 1u) % TETRA_MEMBERS_MAX);
}

// Basic service (14.8.2): encryption, then the communication type
static void service(tetra_call_t *c, uint8_t s)
{
	c->enc = (s & 0x10u) != 0;
	c->individual = (s & 0x0Cu) == 0;
	c->data = (s >> 5) != 0;
}

static tetra_call_t *call_of(tetra_follow_t *f, uint8_t um)
{
	for (unsigned i = 0; i < TETRA_CALLS_MAX; i++)
		if (f->call[i].um == um)
			return &f->call[i];
	return NULL;
}

bool tetra_follow_wants(const tetra_follow_t *f, const tetra_call_t *c)
{
	if (c == NULL || !c->ssi || c->enc || c->data)
		return false;
	if (c->individual)
		return f->private_calls && (f->groups_n == 0 || member(f, c->ssi) || member(f, c->party));
	return wanted(f, c->ssi);
}

bool tetra_follow_shows(const tetra_follow_t *f, const tetra_call_t *c)
{
	return c->um && c->live && f->now - c->ms <= SEEN_MS;
}

static bool same_hz(uint32_t a, uint32_t b) { return (a > b ? a - b : b - a) <= 3000u; }

static void follow_end(tetra_follow_t *f)
{
	const tetra_call_t *c = call_of(f, f->follow_um);

	f->call_dbm = 0;
	f->speech_weak = 0;

	f->left_ssi = c ? c->ssi : 0;
	f->left_ms = f->now;
	f->follow_um = 0;
	go(f, f->cell_hz, TETRA_CAMPED, true);
}

// What to hear changed: a call that is no longer wanted ends
static void changed(tetra_follow_t *f)
{
	f->left_ssi = 0;
	if (f->play_um && !tetra_follow_wants(f, call_of(f, f->play_um)))
		f->play_um = 0;
	if (f->state == TETRA_FOLLOWING && !tetra_follow_wants(f, call_of(f, f->follow_um)))
		follow_end(f);
}

void tetra_follow_groups(tetra_follow_t *f, const uint32_t *ssi, uint8_t n)
{
	f->groups_n = n < TETRA_GROUPS_MAX ? n : TETRA_GROUPS_MAX;
	if (f->groups_n)
		memcpy(f->groups, ssi, f->groups_n * sizeof *ssi);
	f->member_at = 0;
	memset(f->member, 0, sizeof f->member);
	changed(f);
}

void tetra_follow_private(tetra_follow_t *f, bool on)
{
	f->private_calls = on;
	changed(f);
}

void tetra_follow_res(void *follow, const tetra_res_t *r)
{
	tetra_follow_t *f = follow;
	tetra_call_t *c;
	uint32_t hz;
	bool fresh;

	if (f->state != TETRA_CAMPED && f->state != TETRA_FOLLOWING)
		return;
	if (r->addr_type != 6 || r->usage_marker < 4) {
		// A later PDU of a call names the group without its marker: who talks now
		for (unsigned i = 0; i < TETRA_CALLS_MAX && r->party && r->ssi; i++)
			if (f->call[i].um && f->call[i].ssi == r->ssi && !f->call[i].individual) {
				f->call[i].party = r->party;
				tetra_follow_learn(f, &f->call[i]);
			}
		if (r->pdu == TETRA_D_SETUP && r->ssi) {
			unsigned i = 0;

			while (i < TETRA_SETUPS_MAX && f->setup[i].ssi != r->ssi)
				i++;
			if (i == TETRA_SETUPS_MAX) {
				i = f->setup_at;
				f->setup_at = (uint8_t)((i + 1u) % TETRA_SETUPS_MAX);
			}
			f->setup[i].ssi = r->ssi;
			f->setup[i].party = r->party;
			f->setup[i].service = r->service;
			f->setup[i].ms = f->now;
		}
		return;
	}
	c = call_of(f, r->usage_marker);
	fresh = !c || c->ssi != r->ssi;
	if (!c) {
		c = &f->call[0];		// a free entry, else the one quiet for longest
		for (unsigned i = 0; i < TETRA_CALLS_MAX && c->um; i++)
			if (!f->call[i].um || (int32_t)(f->call[i].ms - c->ms) < 0)
				c = &f->call[i];
		memset(c, 0, sizeof *c);
	} else if (c->ssi != r->ssi) {
		memset(c, 0, sizeof *c);	// the marker is another call's now
	}
	c->um = r->usage_marker;
	c->ssi = r->ssi;
	c->ms = f->now;
	for (unsigned i = 0; fresh && i < TETRA_SETUPS_MAX; i++)
		if (f->setup[i].ssi == r->ssi && f->now - f->setup[i].ms < SETUP_MS) {
			service(c, f->setup[i].service);	// what the announcement said of it
			c->party = f->setup[i].party;
		}
	if (r->party)
		c->party = r->party;
	if (r->enc && !r->dec)
		c->enc = true;		// not decrypted: its traffic can't be heard
	if (r->pdu == TETRA_D_SETUP) {
		service(c, r->service);
	} else if (r->pdu == TETRA_D_CONNECT) {
		c->individual = true;		// only the caller of an individual call is sent one with a traffic channel
	}
	tetra_follow_learn(f, c);
	if (f->state != TETRA_CAMPED || !r->alloc || !tetra_follow_wants(f, c))
		return;
	hz = tetra_dl_hz(f->dl, r->carrier, 0, 0);
	if (!hz || same_hz(hz, f->hz) || f->play_um)
		return;				// on this carrier: pick hears it
	if (c->ssi == f->left_ssi && f->now - f->left_ms < LEFT_MS)
		return;
	f->follow_um = c->um;
	f->alive = f->now;
	go(f, hz, TETRA_FOLLOWING, true);
}

// The call to hear: the one being heard while it shows, else the first wanted one that does. Calls on other timeslots
// wait a little: a pause or a hole in the reception is no reason to jump to them
static void pick(tetra_follow_t *f)
{
	const tetra_call_t *c = call_of(f, f->play_um);

	if (f->play_um && tetra_follow_wants(f, c) && f->now - c->ms <= SHOWN_MS)
		return;
	f->play_um = 0;
	c = call_of(f, f->held_um);
	if (f->held_um && c && c->live && tetra_follow_wants(f, c)) {
		if (f->now - c->ms <= SHOWN_MS) {
			f->play_um = f->held_um;
			return;
		}
		if (f->now - c->ms <= SEEN_MS)
			return;
	}
	f->held_um = 0;
	for (unsigned i = 0; i < TETRA_CALLS_MAX; i++) {
		c = &f->call[i];
		if (c->um && c->live && tetra_follow_wants(f, c) && f->now - c->ms <= SHOWN_MS) {
			f->play_um = f->held_um = c->um;
			return;
		}
	}
}

// The neighbors to measure or try, in the order the network gives them
static void neighbors(tetra_follow_t *f)
{
	f->cand_n = 0;
	f->cand_at = 0;
	for (unsigned i = 0; i < f->dl->nb_n && i < TETRA_NB_MAX; i++) {
		uint32_t hz = tetra_dl_hz(f->dl, f->dl->nb[i].carrier, f->dl->nb[i].band, f->dl->nb[i].offset);

		if (hz && !same_hz(hz, f->cell_hz))
			f->cand[f->cand_n++] = hz;
	}
}

static void next_candidate(tetra_follow_t *f)
{
	if (++f->cand_at < f->cand_n) {
		go(f, f->cand[f->cand_at], TETRA_TRYING, false);
		return;
	}
	f->state = TETRA_LOST;
	f->play_um = 0;
	memset(f->call, 0, sizeof f->call);
}

// The level a neighbor had at the last measurement, or none
static int16_t last_dbm(const tetra_follow_t *f, uint32_t hz)
{
	for (unsigned i = 0; i < f->meas_n; i++)
		if (same_hz(f->meas_hz[i], hz))
			return f->meas_dbm[i];
	return INT16_MIN;
}

static void lost(tetra_follow_t *f)
{
	neighbors(f);
	// The strongest at the last measurement first (the cell was likely going then), the rest in the network's order
	for (unsigned i = 1; i < f->cand_n; i++) {
		uint32_t hz = f->cand[i];
		int16_t dbm = last_dbm(f, hz);
		unsigned k = i;

		for (; k > 0 && last_dbm(f, f->cand[k - 1]) < dbm; k--)
			f->cand[k] = f->cand[k - 1];
		f->cand[k] = hz;
	}
	f->cand[f->cand_n++] = f->cell_hz;	// it may be back
	go(f, f->cand[0], TETRA_TRYING, false);
}

static void measured(tetra_follow_t *f)
{
	unsigned best = 0, db = 6;
	uint32_t to;

	for (unsigned i = 1; i < f->cand_n; i++)
		if (f->cand_dbm[i] > f->cand_dbm[best])
			best = i;
	// The network's own hysteresis, 2 dB a step: the fast reselection's when this cell is weak
	if (f->dl->resel) {
		db = 2u * (f->weak >= WEAK_MIN || f->urgent ? f->dl->resel & 15u : (f->dl->resel >> 4) & 15u);
		if (db < 2)
			db = 2;
	}
	f->measures++;
	f->meas_cell_dbm = f->cell_dbm;
	f->meas_db = (uint8_t)db;
	f->meas_n = f->cand_n < TETRA_NB_MAX ? f->cand_n : TETRA_NB_MAX;
	for (unsigned i = 0; i < f->meas_n; i++) {
		f->meas_hz[i] = f->cand[i];
		f->meas_dbm[i] = f->cand_dbm[i];
	}
	f->urgent = false;
	if (f->cand_dbm[best] < f->cell_dbm + (int)db) {
		uint8_t weak = f->weak;

		if (f->futile < FUTILE_MAX)
			f->futile++;
		go(f, f->back_hz, f->back, true);	// the cell, or the call's carrier
		f->weak = weak;
		return;
	}
	f->futile = 0;
	f->moves++;
	f->speech_weak = 0;
	f->call_dbm = 0;
	to = f->cand[best];
	f->cand[0] = to;
	f->cand[1] = f->cell_hz;
	f->cand_n = 2;
	f->cand_at = 0;
	go(f, to, TETRA_TRYING, false);
}

static void camped(tetra_follow_t *f, int16_t rssi)
{
	const tetra_dl_t *d = f->dl;
	bool busy;
	uint32_t quiet = f->now - f->scan_ms;

	if (f->play_um)
		f->heard_ms = f->now;
	busy = f->heard_ms && f->now - f->heard_ms < HANG_MS;

	// No bursts, or (the measurements every FAILING_SCAN_MS retune, which starts the burst timer again) no good block
	if (f->now - f->burst_ms > LOST_MS || f->failing >= LOST_MS / WINDOW_MS) {
		lost(f);
		return;
	}
	// On one of the cell's other carriers: the calls are announced on the main one
	if (d->sysinfo && d->main_hz && !same_hz(d->main_hz, f->hz) && !busy &&
	    (d->main_hz != f->bad_main || f->now - f->bad_main_ms > MAIN_RETRY_MS)) {
		f->cand[0] = d->main_hz;
		f->cand[1] = f->hz;
		f->cand_n = 2;
		f->cand_at = 0;
		f->bad_main = d->main_hz;	// cleared when it answers
		f->bad_main_ms = f->now;
		go(f, d->main_hz, TETRA_TRYING, false);
		return;
	}
	if (f->now - f->win_ms >= WINDOW_MS) {
		uint32_t g = d->crc_good - f->good, b = d->crc_bad - f->bad;

		f->win_ms = f->now;
		f->avg_dbm = f->avg_dbm ? (int16_t)((f->avg_dbm * 7 + rssi) / 8) : rssi;
		f->good = d->crc_good;
		f->bad = d->crc_bad;
		f->poor = g + b == 0 || b * 3 > g + b;
		f->failing = g == 0 ? (uint8_t)(f->failing < 0xFF ? f->failing + 1u : 0xFF) : 0;
		// Fading comes and goes: a good window takes back one bad one, not all
		if (f->poor || b * 10 > g + b)
			f->weak = (uint8_t)(f->weak < WEAK_MAX ? f->weak + 2u : WEAK_MAX);
		else if (f->weak)
			f->weak--;
	}
	if (!f->roam || !d->nb_n || (busy && f->failing < FAILING_MIN))
		return;
	if (f->futile && f->avg_dbm && f->avg_dbm < f->meas_cell_dbm - FUTILE_DB)
		f->futile = 0;			// weaker than when it was measured: things changed
	if (quiet > SCAN_GOOD_MS || (f->failing >= FAILING_MIN && quiet > FAILING_SCAN_MS) ||
	    (f->weak >= WEAK_MIN && quiet > ((f->poor ? SCAN_POOR_MS : SCAN_WEAK_MS) << f->futile))) {
		uint8_t weak = f->weak;

		f->urgent = f->failing >= FAILING_MIN;	// the fast reselection's hysteresis
		f->scan_ms = f->now;
		f->cell_dbm = f->avg_dbm ? f->avg_dbm : rssi;	// against the neighbors: not a dip of the moment
		neighbors(f);
		if (f->cand_n) {
			f->back = TETRA_CAMPED;
			f->back_hz = f->cell_hz;
			go(f, f->cand[0], TETRA_MEASURING, true);
			f->weak = weak;
		}
	}
}

// In a call: measured now, back on the call's carrier when no neighbor is better
static bool measure_in_call(tetra_follow_t *f, int16_t rssi)
{
	uint8_t weak = f->weak;
	int16_t dbm = f->state == TETRA_FOLLOWING ? f->call_dbm : f->avg_dbm;

	if (f->state != TETRA_CAMPED && f->state != TETRA_FOLLOWING)
		return false;
	neighbors(f);
	if (!f->cand_n)
		return false;
	f->scan_ms = f->now;
	f->cell_dbm = dbm ? dbm : rssi;
	f->back = f->state;
	f->back_hz = f->state == TETRA_FOLLOWING ? f->hz : f->cell_hz;
	f->urgent = true;
	f->speech_weak = 0;
	go(f, f->cand[0], TETRA_MEASURING, true);
	f->weak = weak;
	return true;
}

bool tetra_follow_reselect(tetra_follow_t *f)
{
	if (!f->roam || !f->dl->nb_n || f->state == TETRA_LOST)
		return false;
	if (f->state == TETRA_CAMPED || f->state == TETRA_FOLLOWING)
		f->ask = true;		// at the next tick, with its level
	return true;			// measuring or trying already: that is the search
}

void tetra_follow_speech(tetra_follow_t *f, unsigned frames, unsigned bad)
{
	f->speech_n = (uint16_t)(f->speech_n + frames < 0xFFFFu ? f->speech_n + frames : 0xFFFFu);
	f->speech_bad = (uint16_t)(f->speech_bad + bad < 0xFFFFu ? f->speech_bad + bad : 0xFFFFu);
}

// The call's speech, judged as the cell's blocks are: a third of it bad for about three seconds measures the neighbors,
// every 10 s at most (doubled by each measurement that found nothing better)
static void speech(tetra_follow_t *f, int16_t rssi)
{
	bool in_call = f->state == TETRA_FOLLOWING || (f->state == TETRA_CAMPED && f->play_um);

	if (f->now - f->speech_win_ms < WINDOW_MS)
		return;
	f->speech_win_ms = f->now;
	if (f->state == TETRA_FOLLOWING)
		f->call_dbm = f->call_dbm ? (int16_t)((f->call_dbm * 3 + rssi) / 4) : rssi;
	if (!in_call) {
		f->speech_weak = 0;
	} else if (f->speech_n >= SPEECH_MIN) {
		if (f->speech_bad * 3u > f->speech_n)
			f->speech_weak = (uint8_t)(f->speech_weak < WEAK_MAX ? f->speech_weak + 2u : WEAK_MAX);
		else if (f->speech_weak)
			f->speech_weak--;
	}
	f->speech_n = f->speech_bad = 0;
	if (in_call && f->roam && f->speech_weak >= WEAK_MIN &&
	    f->now - f->scan_ms > (SPEECH_SCAN_MS << f->futile) && measure_in_call(f, rssi))
		f->speech_asked++;
}

void tetra_follow_tick(tetra_follow_t *f, uint32_t now_ms, int16_t rssi_dbm)
{
	tetra_dl_t *d = f->dl;

	f->now = now_ms;
	if (d->bursts != f->bursts) {
		f->bursts = d->bursts;
		f->burst_ms = now_ms;
	}
	for (unsigned i = 0; i < TETRA_CALLS_MAX; i++) {
		tetra_call_t *c = &f->call[i];

		if (!c->um)
			continue;
		if (d->um_seen[c->um >> 5] & (1u << (c->um & 31u))) {
			c->ms = now_ms;
			c->live = true;
		} else if (now_ms - c->ms > CALL_MS && c->um != f->follow_um)
			c->um = 0;
	}
	if (f->state == TETRA_FOLLOWING && (d->um_seen[f->follow_um >> 5] & (1u << (f->follow_um & 31u))))
		f->alive = now_ms;
	d->um_seen[0] = d->um_seen[1] = 0;

	if (f->ask) {
		f->ask = false;
		if (measure_in_call(f, rssi_dbm))
			f->asked++;
	}
	speech(f, rssi_dbm);

	switch (f->state) {
	case TETRA_CAMPED:
		pick(f);
		camped(f, rssi_dbm);
		break;
	case TETRA_FOLLOWING:
		pick(f);
		if (f->play_um)
			f->heard_ms = now_ms;
		if (now_ms - f->alive > CALL_MS || now_ms - f->since > FOLLOW_MAX_MS)
			follow_end(f);
		break;
	case TETRA_MEASURING:
		if (now_ms - f->since < MEASURE_MS)
			break;
		f->cand_dbm[f->cand_at] = rssi_dbm;
		if (++f->cand_at < f->cand_n) {
			uint8_t weak = f->weak;

			go(f, f->cand[f->cand_at], TETRA_MEASURING, true);
			f->weak = weak;
		} else {
			measured(f);
		}
		break;
	case TETRA_TRYING:
		if (d->valid) {
			if (f->cell_hz != f->hz)
				memset(f->call, 0, sizeof f->call);
			f->cell_hz = f->hz;
			if (f->bad_main == f->hz)
				f->bad_main = 0;
			f->state = TETRA_CAMPED;
			f->scan_ms = f->since = now_ms;
		} else if (now_ms - f->since > TRY_MS) {
			next_candidate(f);
		}
		break;
	case TETRA_LOST:
		break;
	}
}

const tetra_call_t *tetra_follow_playing(const tetra_follow_t *f)
{
	for (unsigned i = 0; i < TETRA_CALLS_MAX; i++)
		if (f->play_um && f->call[i].um == f->play_um)
			return &f->call[i];
	return NULL;
}
