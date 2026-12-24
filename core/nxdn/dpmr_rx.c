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

#if CONFIG_DPMR_AES
void dpmr_call_rx_clear_aes(dpmr_call_rx_t *c)
{
	nxdn_aes_wipe(&c->aes_key, sizeof c->aes_key);
	c->aes_doubt = false;
	c->aes_have_key = c->aes_head = c->aes_placed = c->aes_running = false;
	c->aes_got = c->aes_tries = 0;
	c->aes_next = 0;
	c->call.aes_ready = false;
}

static bool is_aes(const dpmr_call_rx_t *c) { return c->call.vcall.cipher == NXDN_CIPHER_AES; }

// What the key header or a superframe announced: the call's key, and the MI of the superframe that comes next
static void announced(dpmr_call_rx_t *c, const dpmr_pi_t *pi)
{
	if (pi->alg != DPMR_AES_ALG)
		return;
	c->aes_next = pi->mi;
	if (is_aes(c) && c->call.vcall.key_id == pi->key_id)
		return;
	c->call.vcall.cipher = NXDN_CIPHER_AES;
	c->call.vcall.key_id = pi->key_id;
	c->call.iv = false;
	c->call.aes_ready = false;
	if (c->sink->update)
		c->sink->update(&c->call, c->ctx);	// the engine puts the key in
}

// The frame's place in its superframe, and the superframe's MI: as announced, else the one after the last
// False: the CCH gives another place, for the first time. Its CRC is only 7 bits, so a damaged one may read: the place
// is kept, but the frame is not played, in case frames are missing
static bool aes_place(dpmr_call_rx_t *c, const dpmr_cch_t *cc)
{
	bool sure = true;

	if (cc && c->aes_placed && cc->fn != c->aes_fn && !c->aes_doubt) {
		c->aes_doubt = true;
		cc = NULL;
		sure = false;
	} else if (cc) {
		c->aes_doubt = false;
	}
	if (cc && c->aes_placed && cc->fn != c->aes_fn) {
		c->aes_running = false;		// frames are missing: wait for the next announcement
		c->aes_next = 0;
		c->aes_got = 0;
	}
	if (cc) {
		c->aes_fn = cc->fn;
		c->aes_placed = true;
	}
	if (!c->aes_placed || c->aes_fn != 0)
		return sure;
	c->aes_got = 0;
	if (c->aes_next)
		c->aes_mi = c->aes_next;
	else if (c->aes_running)
		c->aes_mi = dmrAesMiNext(c->aes_mi);
	c->aes_running = c->aes_running || c->aes_next != 0;
	c->aes_next = 0;
	return sure;
}

static void aes_ready(dpmr_call_rx_t *c)
{
	bool ready = is_aes(c) && c->aes_have_key && c->aes_running;

	if (c->call.aes_ready == ready)
		return;
	c->call.aes_ready = ready;
	if (c->sink->update)
		c->sink->update(&c->call, c->ctx);
}

// After the frame's voice: its bytes of the announcement, and on to the next place
static void aes_next(dpmr_call_rx_t *c, const dpmr_cch_t *cc)
{
	dpmr_pi_t pi;

	if (cc && cc->version == DPMR_VERSION_MFR && cc->mode == 1) {
		c->aes_wire[2 * cc->fn] = (uint8_t)(cc->sld >> 9);
		c->aes_wire[2 * cc->fn + 1] = (uint8_t)cc->sld;
		c->aes_got |= (uint8_t)(1u << cc->fn);
	}
	if (c->aes_placed && c->aes_fn == 3 && c->aes_got == 0x0F && dpmr_aes_unwire(c->aes_wire, &pi))
		announced(c, &pi);
	c->aes_fn = (uint8_t)((c->aes_fn + 1u) & 3u);
}

// The key header: algorithm, key ID and MI where a header has its IDs
static bool key_header(const air_frame_t *f, unsigned at, dpmr_pi_t *pi)
{
	dpmr_mi_t mi;

	if (!(dpmr_mi_decode(f->hard + at + 6, &mi) || dpmr_mi_decode(f->hard + at + 24, &mi)) ||
	    mi.mt != DPMR_AES_KEY_MT || mi.version != DPMR_VERSION_MFR || mi.mi_type != DPMR_AES_MI_TYPE)
		return false;
	*pi = (dpmr_pi_t){ (uint8_t)(mi.called >> 16), (uint8_t)(mi.called >> 8), mi.called << 24 | mi.calling };
	return pi->mi != 0;
}
#endif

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
	c->v_votes = 0;
	c->active = true;
#if CONFIG_DPMR_AES
	dpmr_call_rx_clear_aes(c);
#endif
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

#if CONFIG_DPMR_AES
static bool key_follows(const dpmr_mi_t *mi)
{
	return mi->mt == 0 && mi->version == DPMR_VERSION_MFR && mi->mi_type == DPMR_AES_MI_TYPE && mi->mi_det == DPMR_AES_ALG;
}
#endif

// The header's MI: both IDs at once
static void header(dpmr_call_rx_t *c, const air_frame_t *f)
{
	dpmr_mi_t mi;
	bool ok = dpmr_mi_decode(f->hard + 6, &mi) || dpmr_mi_decode(f->hard + 24, &mi);

	c->stats.headers++;
	if (c->active)
		call_end(c);		// a new transmission: whatever was in hand is over
#if CONFIG_DPMR_AES
	dpmr_pi_t pi;

	// Neither copy reads: no call yet, so the search goes on at once and finds a key header, or the first superframe
	if (!ok)
		return;
	if (key_header(f, 0, &pi)) {		// the header before it was missed: the IDs come from the CCHs
		call_start(c, f->rssi_dbm);
		c->call.late = true;
		c->call.iv = true;
		if (c->sink->start)
			c->sink->start(&c->call, c->ctx);
		c->aes_placed = true;
		announced(c, &pi);
		return;
	}
#endif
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
	c->call.iv = ok && mi.version == DPMR_VERSION_MFR;	// encrypted some way: not played
#if CONFIG_DPMR_AES
	c->aes_head = ok && key_follows(&mi);
#endif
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
		c->call.iv = cc.version == DPMR_VERSION_MFR;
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
	// Manufacturer specific content is not voice we can play. Two CCHs in a row, so a wrong one changes nothing
	if (ok) {
		bool mfr = cc.version == DPMR_VERSION_MFR;
		bool was = c->call.iv || c->call.vcall.cipher != NXDN_CIPHER_NONE;

		c->v_votes = mfr != was ? (uint8_t)(c->v_votes + 1u) : 0;
		if (c->v_votes >= 2) {
			c->v_votes = 0;
			c->call.iv = mfr;
			c->call.vcall.cipher = NXDN_CIPHER_NONE;
			if (c->sink->update)
				c->sink->update(&c->call, c->ctx);
		}
	}
#if CONFIG_DPMR_AES
	uint8_t ks[DPMR_AES_FRAME_KS];

	if (c->call.iv && c->aes_tries < DPMR_AES_TRIES)
		c->aes_tries++;
	bool sure = aes_place(c, ok ? &cc : NULL);
	aes_ready(c);
	if (is_aes(c)) {
		if (c->call.aes_ready)
			dpmr_aes_keystream(&c->aes_key, c->aes_mi, c->aes_fn, ks);
		for (unsigned i = 0; i < 4 && c->call.aes_ready && sure; i++) {
			uint8_t tch[DPMR_TCH_BYTES];

			memcpy(tch, frame + 12 + i * DPMR_TCH_BYTES, sizeof tch);
			if (!dpmr_aes_tch(ks + i * DPMR_AES_TCH_KS, tch))
				continue;
			c->stats.voice++;
			if (c->sink->voice)
				c->sink->voice(tch, c->ctx);
		}
		aes_next(c, ok && sure ? &cc : NULL);
		return;
	}
	aes_next(c, ok && sure ? &cc : NULL);
#endif
	for (unsigned i = 0; i < 4 && !c->call.iv; i++) {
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
#if CONFIG_DPMR_AES
	{
		// The key header (a preamble and a header) comes with the header that announces it, in a second piece
		dpmr_mi_t mi;

		if (f->nsyms < DPMR_HEADER_SYMS)
			return AIR_HEAD_AGAIN | DPMR_HEADER_SYMS;
		if ((dpmr_mi_decode(f->hard + 6, &mi) || dpmr_mi_decode(f->hard + 24, &mi)) && key_follows(&mi))
			return DPMR_BLOCK_SYMS + DPMR_HEADER_SYMS;
	}
#endif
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
#if CONFIG_DPMR_AES
	if (c->aes_head) {
		dpmr_pi_t pi;

		c->aes_head = false;
		if (f->offset == DPMR_BLOCK_SYMS && f->nsyms >= DPMR_HEADER_SYMS) {
			if (key_header(f, 0, &pi)) {
				c->aes_fn = 0;
				c->aes_placed = true;
				announced(c, &pi);
			}
			return;
		}
	}
#endif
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
