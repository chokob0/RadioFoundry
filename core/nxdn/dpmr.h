// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// dPMR Mode 1 voice receive (ETSI TS 102 658 V2.6.1, docs/spec/dpmr.md): the framer's table for the mode and a call
// on top of it, handed to the NXDN call sink (nxdn.h) so the NXDN engine runs dPMR as it runs NXDN. The modulation is
// NXDN 4800's (clause 14.2: 2400 symbols/s 4FSK, +/-1050 Hz outer, root raised cosine 0.2, the same dibit map).
//
// A transmission is a preamble, the header (FS1, MI, channel code, MI again: 156 symbols), voice superframes of four
// 192-symbol frames (FS2 or the channel code, CCH, four TCH) and the End frame (FS3 and END: 48 symbols). The framer
// takes a superframe's frames two at a time: a unit of 384 symbols opens with FS2 (frames 1 and 3 of four), so the
// channel code in between is never a missed sync. The unit comes in two pieces of one frame each.
#ifndef RFOUNDRY_DPMR_H
#define RFOUNDRY_DPMR_H

#include "nxdn.h"
#include "dpmr_frame.h"

#define DPMR_HEADER_SYMS	(DPMR_HEADER_BITS / 2)	// 156
#define DPMR_FRAME_SYMS		(DPMR_FRAME_BITS / 2)	// 192
#define DPMR_PAIR_SYMS		(2 * DPMR_FRAME_SYMS)	// the framer's unit for payload
// A late entry hears a whole announcement within two superframes: until then the call may still be one we can play
#define DPMR_AES_TRIES		8u
#define DPMR_END_SYMS		(DPMR_END_BITS / 2)	// 48

// air_frame_t.sync_id
enum { DPMR_SYNC_FS1, DPMR_SYNC_FS2, DPMR_SYNC_FS3 };

typedef struct {
	uint32_t calls, frames, headers, cch_fail, voice, ends;
} dpmr_rx_stats_t;

typedef struct {
	const nxdn_call_sink_t *sink;
	void *ctx;
	bool active;
	nxdn_call_t call;
	uint32_t id_part[2];		// called and calling as the CCH brings them, a 12-bit half per frame
	uint8_t id_have;		// bit fn: the half of frame fn is in
	uint8_t v_votes;		// CCHs in a row that say the other of standard and manufacturer specific
#if CONFIG_DPMR_AES
	// (docs/spec/dpmr.md 5) aes_key, aes_have_key: the key of the call's key ID, put in by the engine
	aes256_ctx_t aes_key;
	bool aes_have_key;
	bool aes_head;			// a key header follows the header in hand
	bool aes_doubt;			// the last CCH that read gave another place
	bool aes_placed, aes_running;	// aes_fn is known; mi is this superframe's
	uint8_t aes_fn;			// the frame that comes next
	uint8_t aes_tries;		// frames without an announcement in a call that is not standard
	uint8_t aes_got;		// bit fn: the superframe's announcement has frame fn's bytes
	uint8_t aes_wire[DPMR_AES_WIRE_BYTES];
	uint32_t aes_mi, aes_next;	// this superframe's; the next one's as announced (0: not)
#endif
	dpmr_rx_stats_t stats;
} dpmr_call_rx_t;

extern const air_mode_t dpmr_air_mode;

void dpmr_call_rx_init(dpmr_call_rx_t *c, const nxdn_call_sink_t *sink, void *ctx);

#if CONFIG_DPMR_AES
void dpmr_call_rx_clear_aes(dpmr_call_rx_t *c);		// the key wiped
#endif

// The dial string ("1234567", a talkgroup with '*' wildcards, "*******" for all) of an air interface ID made by
// dpmr_id_from_dial, for display; false when it maps to none
bool dpmr_dial_from_id(uint32_t id, char out[8]);

#endif
