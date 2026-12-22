// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// TETRA receive on the radio (core/tetra, docs/spec/tetra.md): the receiver fed by the board's wide discriminator tap
// (hal_baseband_t.rx_wide_start) while Tools > TETRA is open. Receive only: the radio core holds the channel and
// refuses PTT meanwhile (RREQ_TETRA, radio_sm.c)
#ifndef RADIO_TETRA_H
#define RADIO_TETRA_H

#include "config.h"
#if CONFIG_TETRA
#include <stdbool.h>
#include <stdint.h>
#include "codeplug/codeplug.h"
#include "radio/radio_air.h"
#include "tetra/tetra_rx.h"

// The radio task, with the modem held: false when the board or the memory can't
bool radio_tetra_begin(void);
void radio_tetra_end(void);
bool radio_tetra_running(void);

// A TETRA channel (channel-modes.md 4, kinds 13 and 14): the mode set on a channel just read, false when it isn't one
// or this radio can't; the receiver on ch, until radio_tetra_end; whether it runs for a channel, not for Tools > TETRA;
// whether a call is being heard
bool radio_tetra_fits(void);
bool radio_tetra_take(channel_t *ch);
bool radio_tetra_channel(const channel_t *ch);
bool radio_tetra_on_channel(void);
bool radio_tetra_heard(void);
extern const radio_air_ops_t radio_tetra_air;	// never transmits
bool radio_tetra_streaming(void);	// its audio stream is open: beeps are mixed into it
// The frequency to listen on as the receiver asked last (RREQ_TETRA), and the level there for it
uint32_t radio_tetra_hz(void);
void radio_tetra_level(int16_t rssi_dbm);

// radio_task.c: from any task. on: open the receiver or give the channel back; retune: the frequency above
void radio_req_tetra(bool on);
void radio_req_tetra_tune(void);

typedef struct {
	uint32_t begins, begin_fails;
	uint32_t blocks, gaps, dropped;		// the tap's, and those that found the queue full
	uint32_t tunes, work_us, span_us;	// the receiver's CPU time, over this long
	uint32_t turn_us, wait_us, lock_us;	// the longest: work on one block, pause between two, wait for the lock
	uint32_t stack_free;			// bytes of its task's stack never used
	uint32_t crc_good, crc_bad;
	uint32_t voice_frames, voice_full, voice_dry;	// decoded; found the audio queue full; the queue ran dry in a call
	uint32_t voice_bad, voice_fill, voice_cut;	// frames made up, timeslots lost among them; holes heard within a call
	uint32_t audio_blocks;
	uint32_t trail_n;			// timeslots of speech since it opened; the last ones (tetra_rx.h)
	char trail[TETRA_TRAIL + 1];
	uint8_t err_deg;
	bool locked, running;
} radio_tetra_stats_t;
// What is kept across power off (SETTINGS_BLOB_TETRA): loaded at start-up, saved when Tools > TETRA closes and at power
// off if it changed. Save and load take the storage lock and save writes flash: housekeeping or the power-off path
void radio_tetra_load(void);
void radio_tetra_save(void);
void radio_tetra_power_off(void);	// the save at power off: an open TETRA screen opens again at start-up
void radio_tetra_stats(radio_tetra_stats_t *st);
// ui_svc_tetra_view's picture, for another task than the UI's (the debug link)
bool radio_tetra_view(tetra_view_t *v);
// Roaming, for the debug link: the cell's reselection parameters (18.5.4), its neighbors, the last measurement of them
typedef struct {
	uint16_t resel, measures, moves;
	uint16_t asked, speech_asked;		// measurements in a call: asked by hand, by bad speech
	uint8_t speech_weak;
	int16_t cell_dbm;
	uint8_t nb_n, meas_n, db;
	uint32_t nb_hz[TETRA_NB_MAX], meas_hz[TETRA_NB_MAX];
	int16_t meas_dbm[TETRA_NB_MAX];
	uint8_t slots[4];			// each timeslot's last AACH (tetra_dl.h); a usage marker from 4 on: traffic
	uint8_t failing;			// windows in a row with nearly every block bad (tetra_follow.h)
	uint32_t group, talker;			// the call played: its group, who talks (0 not known)
} radio_tetra_roam_t;
bool radio_tetra_roam(radio_tetra_roam_t *r);
// The speech timeslots not right at a fair level (tetra_rx.h), for the debug link
typedef struct {
	tetra_ev_t ev[TETRA_EV];	// oldest first
	uint8_t n;
	uint32_t total;			// since the start
	uint16_t weak_avg;		// in the right ones, x4
	uint16_t cost_avg;		// ... the speech decoder's path cost, x4
	uint32_t snap_addr, snap_seq;	// the tap's last snapshot, snap_len samples (0 no room), for READ_MEM
	uint16_t snap_len;
} radio_tetra_ev_t;
bool radio_tetra_ev(radio_tetra_ev_t *e);

#endif	// CONFIG_TETRA
#endif
