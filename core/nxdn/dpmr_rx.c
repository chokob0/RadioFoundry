// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// dPMR Mode 1 voice receive (dpmr.h)
#include "dpmr.h"
#include "config.h"
#include "../../hal/hal_radio.h"

#include <string.h>

// Clause 6.1.1: FS1 (24 symbols) opens the header, FS2 (12) frames 1 and 3 of a superframe, FS3 (12) the End frame
#define DPMR_SYNCS \
	.nsyncs = 3, \
	.sync = { \
		{ .id = DPMR_SYNC_FS1, .nsyms = 24, .max_errs = 3, .flags = AIR_SYNC_START_ONLY, .frame_at = 0, \
		  .syms = { 0x57, 0xFF, 0x5F, 0x75, 0xD5, 0x77 } }, \
		{ .id = DPMR_SYNC_FS2, .nsyms = 12, .max_errs = 2, .frame_at = 0, .syms = { 0x5F, 0xF7, 0x7D } }, \
		{ .id = DPMR_SYNC_FS3, .nsyms = 12, .max_errs = 2, .frame_at = 0, .syms = { 0x7D, 0xDF, 0xF5 } }, \
	}

// ── Fields ──
// The CCH is symbols 12..47 of a frame: bytes 3..11 of the packed dibits
static bool cch(const uint8_t *frame, dpmr_cch_t *c)
{
	return dpmr_cch_decode(frame + 3, c);
}

static void call_start(dpmr_call_rx_t *c, int16_t rssi)
{
	memset(&c->call, 0, sizeof c->call);
	c->call.have_vcall = true;		// nothing to wait for: dPMR voice plays from the first frame
	c->call.vcall.msg = NXDN_MSG_VCALL;
	c->call.vcall.call_type = NXDN_CALL_GROUP;
	c->call.vcall.dst = NXDN_ID_ALL;
	c->call.dpmr = true;
	c->call.rssi_dbm = rssi;
	c->id_have = 0;
	c->active = true;
	c->stats.calls++;
}

static void call_end(dpmr_call_rx_t *c)
{
	if (!c->active)
		return;
	c->active = false;
	if (c->sink->end)
		c->sink->end(c->ctx);
}

// The header's MI: both IDs at once
static void header(dpmr_call_rx_t *c, const air_frame_t *f)
{
	dpmr_mi_t mi;
	bool ok = dpmr_mi_decode(f->hard + 6, &mi) || dpmr_mi_decode(f->hard + 24, &mi);

	c->stats.headers++;
	if (c->active)
		call_end(c);		// a new transmission: whatever was in hand is over
	call_start(c, f->rssi_dbm);
	if (ok) {
		c->call.dpmr_called = mi.called;
		c->call.dpmr_calling = mi.calling;
		// The halves the CCH sends next build on these: a half alone never shows an ID made with zeros
		c->id_part[0] = mi.called;
		c->id_part[1] = mi.calling;
		c->call.vcall.cc_opt = mi.emergency ? NXDN_CC_EMERGENCY : 0;
		c->id_have = 0x0F;
	}
	c->call.late = false;
	if (c->sink->start)
		c->sink->start(&c->call, c->ctx);
}

// One payload frame: its CCH (late entry: the IDs come a 12-bit half a frame) and four TCH
static void payload(dpmr_call_rx_t *c, const uint8_t *frame, int16_t rssi)
{
	dpmr_cch_t cc;
	bool ok = cch(frame, &cc);

	c->stats.frames++;
	if (!ok)
		c->stats.cch_fail++;
	if (!c->active) {
		if (!ok)
			return;		// no call yet and nothing that says this is one
		call_start(c, rssi);
		c->call.late = true;
		if (c->sink->start)
			c->sink->start(&c->call, c->ctx);
	}
	if (ok) {
		uint8_t fn = cc.fn & 3u, who = fn >> 1;
		uint32_t *id = &c->id_part[who];

		*id = (fn & 1u) ? (*id & 0xFFF000u) | cc.id12 : (*id & 0xFFFu) | ((uint32_t)cc.id12 << 12);
		c->id_have |= (uint8_t)(1u << fn);
		uint8_t both = (uint8_t)(3u << (2 * who));
		uint32_t *field = who ? &c->call.dpmr_calling : &c->call.dpmr_called;
		bool emergency = cc.emergency;
		if (((c->id_have & both) == both && *field != *id) ||
		    emergency != ((c->call.vcall.cc_opt & NXDN_CC_EMERGENCY) != 0)) {
			if ((c->id_have & both) == both)
				*field = *id;
			c->call.vcall.cc_opt = emergency ? NXDN_CC_EMERGENCY : 0;
			if (c->sink->update)
				c->sink->update(&c->call, c->ctx);
		}
	}
	for (unsigned i = 0; i < 4; i++) {
		c->stats.voice++;
		if (c->sink->voice)
			c->sink->voice(frame + 12 + i * DPMR_TCH_BYTES, c->ctx);
	}
}

// ── The framer's hooks ──
// The unit's length from its sync. A fresh FS2 lock must show a good CCH behind it (12 symbols also turn up in noise
// and voice); in a call a coasted or damaged unit is taken by counting
static uint16_t rx_head(const air_frame_t *f, void *ctx)
{
	dpmr_call_rx_t *c = ctx;
	dpmr_cch_t cc;

	if (f->flags & AIR_FRAME_NO_SYNC)
		return c->active ? DPMR_PAIR_SYMS : 0;
	switch (f->sync_id) {
	case DPMR_SYNC_FS1:
		return DPMR_HEADER_SYMS;
	case DPMR_SYNC_FS3:
		return DPMR_END_SYMS;
	default:
		if (c->active)
			return DPMR_PAIR_SYMS;
		if (f->nsyms < 48)
			return AIR_HEAD_AGAIN | 48u;
		return cch(f->hard, &cc) ? DPMR_PAIR_SYMS : 0;
	}
}

static void rx_frame(const air_frame_t *f, void *ctx)
{
	dpmr_call_rx_t *c = ctx;

	if (f->offset == 0 && !(f->flags & AIR_FRAME_NO_SYNC) && f->sync_id == DPMR_SYNC_FS1) {
		header(c, f);
		return;
	}
	if (f->offset == 0 && !(f->flags & AIR_FRAME_NO_SYNC) && f->sync_id == DPMR_SYNC_FS3) {
		c->stats.ends++;
		call_end(c);
		return;
	}
	// A payload unit: one frame a piece (the buffer holds one), or both when the buffer takes the unit whole
	for (uint16_t at = 0; at + DPMR_FRAME_SYMS <= f->nsyms; at = (uint16_t)(at + DPMR_FRAME_SYMS))
		payload(c, f->hard + at / 4, f->rssi_dbm);
}

static void rx_lost(void *ctx)
{
	call_end(ctx);
}

const air_mode_t dpmr_air_mode = {
	.name = "dPMR",
	.profile = {
		.sym_rate = 2400,
		.levels = 4,
		.shape = AIR_SHAPE_RRC,		// clause 14.2.2.2: root raised cosine 0.2
		.shape_param = 20,
		.dev_outer_hz = 1050,		// clause 14.2.2.1
		.timing = AIR_TIMING_CONTINUOUS,
		.bw = RADIO_BW_12K5,		// a 6.25 kHz channel; the radios' narrowest
		.sync_every_syms = 0,		// FS1 only opens a transmission
		.sync_any_syms = DPMR_PAIR_SYMS,	// FS2 opens every other frame
		.idle = 0x5F,			// +3 +3 -3 -3
		DPMR_SYNCS,
	},
	.frame_syms = DPMR_PAIR_SYMS,
	.head_syms = 12,
	.lost_frames = 3,
	.head = rx_head,
	.rx_frame = rx_frame,
	.rx_lost = rx_lost,
};

void dpmr_call_rx_init(dpmr_call_rx_t *c, const nxdn_call_sink_t *sink, void *ctx)
{
	memset(c, 0, sizeof *c);
	c->sink = sink;
	c->ctx = ctx;
}
