// SPDX-License-Identifier: GPL-3.0-or-later
// Follows a TETRA trunked system with one receiver: which groups to hear, the carrier a call is sent to, and the move to
// a neighbor cell when this one fades (portapack-tetra's rules). It only listens, so it picks cells by what it hears;
// the network never knows. Encrypted calls are never followed; private (individual) ones only with tetra_follow_private.
#ifndef TETRA_FOLLOW_H
#define TETRA_FOLLOW_H

#include "tetra_dl.h"

#define TETRA_GROUPS_MAX	32
#define TETRA_CALLS_MAX		8
#define TETRA_MEMBERS_MAX	32
#define TETRA_SETUPS_MAX	4

typedef struct {
	uint32_t ssi, party;		// the group, and who talks (0 not known)
	uint32_t ms;			// when it last showed
	uint8_t um;			// usage marker, 0: a free entry
	bool enc;			// end-to-end encrypted: shown, not played
	bool individual;		// a private call, ssi the radio called: played only with private_calls
	bool data;			// circuit mode data, as enc
	bool live;			// its traffic was seen on the carrier tuned
} tetra_call_t;

typedef enum {
	TETRA_CAMPED,			// on a control carrier
	TETRA_FOLLOWING,		// on a call's carrier
	TETRA_MEASURING,		// the neighbors' levels
	TETRA_TRYING,			// a candidate cell: waiting for its BSCH
	TETRA_LOST,			// no cell left to try: the owner searches the band and calls tetra_follow_start
} tetra_follow_state_t;

typedef struct {
	tetra_dl_t *dl;
	void (*tune)(void *ctx, uint32_t hz);
	void *ctx;
	tetra_follow_state_t state;
	uint32_t hz;			// tuned now
	uint32_t cell_hz;		// the cell's control carrier
	bool roam;			// look for better cells (tetra_follow_start turns it on)
	uint8_t groups_n;		// 0: every group
	uint32_t groups[TETRA_GROUPS_MAX];
	bool private_calls;		// hear private calls too: every one, or with groups those of their members
	tetra_call_t call[TETRA_CALLS_MAX];
	uint8_t play_um;		// the call to hear: the traffic bursts with this usage marker; 0 none
	// The neighbors' last measurement, for the debug link: their levels against this cell's and the margin wanted
	uint16_t measures, moves;
	uint16_t asked, speech_asked;	// measurements asked during a call: by hand (tetra_follow_reselect), by bad speech
	int16_t meas_cell_dbm;
	uint8_t meas_n, meas_db;
	uint32_t meas_hz[TETRA_NB_MAX];
	int16_t meas_dbm[TETRA_NB_MAX];

	// Private from here on
	uint32_t now, since, alive, left_ssi, left_ms, scan_ms, win_ms, burst_ms, bursts, good, bad;
	uint32_t bad_main, bad_main_ms;	// a main carrier that didn't answer, and when: tried again a minute later
	uint32_t cand[TETRA_NB_MAX + 1];
	int16_t cand_dbm[TETRA_NB_MAX];
	int16_t cell_dbm;
	uint8_t held_um;		// the last one heard, while its place is kept
	uint8_t cand_n, cand_at, follow_um, weak;	// weak: two a bad window, less one a good one
	uint8_t failing;		// windows in a row without a good block
	uint8_t futile;			// measurements in a row that found no better cell: each doubles the wait
	int16_t avg_dbm;		// the cell's level over about 8 s: indoors it swings 15 dB from one second to the next
	bool poor;
	// A measurement in a call: where to come back to when no neighbor is better, and the speech heard meanwhile
	bool ask, urgent;
	tetra_follow_state_t back;
	uint32_t back_hz, speech_win_ms;
	uint16_t speech_n, speech_bad;
	uint8_t speech_weak;		// as weak, for the speech of the call heard
	int16_t call_dbm;		// the call's carrier's level over a few seconds
	uint32_t heard_ms;		// a call last played: its pauses between turns are the call's too
	uint8_t member_at, setup_at;
	uint32_t member[TETRA_MEMBERS_MAX];	// radios heard talking in the groups; a private call names no group
	struct {
		uint32_t ssi, party, ms;
		uint8_t service;
	} setup[TETRA_SETUPS_MAX];	// announced before they had a channel
} tetra_follow_t;

void tetra_follow_init(tetra_follow_t *f, tetra_dl_t *dl, void (*tune)(void *ctx, uint32_t hz), void *ctx);
// On a carrier found by a search or kept from the last use
void tetra_follow_start(tetra_follow_t *f, uint32_t hz, uint32_t now_ms);
// The groups to hear, n 0: all. A call being heard that is no longer wanted ends
void tetra_follow_groups(tetra_follow_t *f, const uint32_t *ssi, uint8_t n);
// Private calls too (off at first), never encrypted ones. With groups set, only when one of the two radios has talked in
// one of them since they were set
void tetra_follow_private(tetra_follow_t *f, bool on);
// Each MAC-RESOURCE: give this, with the follower as context, to tetra_dl_init
void tetra_follow_res(void *follow, const tetra_res_t *r);
// Every 20 to 50 ms, from the task that feeds tetra_dl
void tetra_follow_tick(tetra_follow_t *f, uint32_t now_ms, int16_t rssi_dbm);
// Measure the neighbors now, even in a call, and move to the best one if it beats this cell by the network's fast
// reselection margin. A moment of the call is lost (about 100 ms a neighbor). False: nothing to measure (no network
// cell, roaming off, no neighbors)
bool tetra_follow_reselect(tetra_follow_t *f);
// Speech frames of the call heard, bad ones among them: a call heard badly for a few seconds measures the neighbors
void tetra_follow_speech(tetra_follow_t *f, unsigned frames, unsigned bad);
// Nothing tuned: the state is TETRA_LOST until tetra_follow_start. Direct mode runs the receiver meanwhile
void tetra_follow_stop(tetra_follow_t *f);
// Whether the groups and the private calls setting let a call through; and who talks in one, for the private calls
bool tetra_follow_shows(const tetra_follow_t *f, const tetra_call_t *c);	// its bursts are on this carrier now
bool tetra_follow_wants(const tetra_follow_t *f, const tetra_call_t *c);
void tetra_follow_learn(tetra_follow_t *f, const tetra_call_t *c);
// The call being heard, NULL none
const tetra_call_t *tetra_follow_playing(const tetra_follow_t *f);

#endif
