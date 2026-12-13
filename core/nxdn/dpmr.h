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
	dpmr_rx_stats_t stats;
} dpmr_call_rx_t;

extern const air_mode_t dpmr_air_mode;

void dpmr_call_rx_init(dpmr_call_rx_t *c, const nxdn_call_sink_t *sink, void *ctx);

// The dial string ("1234567", a talkgroup with '*' wildcards, "*******" for all) of an air interface ID made by
// dpmr_id_from_dial, for display; false when it maps to none
bool dpmr_dial_from_id(uint32_t id, char out[8]);

#endif
