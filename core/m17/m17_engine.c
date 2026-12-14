// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 M17Forge contributors
// M17 stream voice on a channel (m17_engine.h).
#include "m17_engine.h"

#include <string.h>

#include "../air/air_syms.h"
#include "../../hal/hal_radio.h"

// The framer's sync ids
enum { SYNC_STREAM, SYNC_PRE_LSF, SYNC_LSF, SYNC_EOT };
// What a frame was taken for
enum { K_NONE, K_STREAM, K_LSF, K_EOT };
// Transmit states
enum { TXS_IDLE, TXS_PREAMBLE, TXS_LSF, TXS_STREAM, TXS_EOT, TXS_DONE };

#define FEC_BAD_BITS	24	// a stream frame whose Viterbi corrected more than this is handed on as bad

const uint8_t m17_c2_silence[M17_C2_BYTES] = { 0x01, 0x00, 0x09, 0x43, 0x9C, 0xE4, 0x21, 0x08 };

// Patterns: dibits packed. Two eight-symbol syncs only: the soft modem fits every pattern at every sample, and four
// (one of 24 symbols) at 4800 symbols/s kept the provider's task busy past the watchdog. A call ends on the frame
// number's last bit or the signal lost; the EOT marker is not searched for
#define M17_SYNCS \
	.idle = M17_PREAMBLE_BYTE, \
	.nsyncs = 2, \
	.sync = { \
		{ .id = SYNC_STREAM, .nsyms = 8, .max_errs = 1, .frame_at = 0, .syms = { 0xFF, 0x5D } }, \
		{ .id = SYNC_LSF, .nsyms = 8, .max_errs = 1, .flags = AIR_SYNC_START_ONLY, .frame_at = 0, \
		  .syms = { 0x55, 0xF7 } }, \
	}

static uint16_t rx_head(const air_frame_t *f, void *ctx);
static void rx_frame(const air_frame_t *f, void *ctx);
static void rx_lost(void *ctx);

const air_mode_t m17_air_mode = {
	.name = "M17",
	.profile = {
		.sym_rate = M17_SYM_RATE,
		.levels = 4,
		.shape = AIR_SHAPE_RRC,
		.shape_param = 50,
		.dev_outer_hz = M17_DEV_OUTER_HZ,
		.timing = AIR_TIMING_CONTINUOUS,
		.bw = RADIO_BW_12K5,
		.sync_every_syms = 0,			// no recurring 24-symbol pattern
		.sync_any_syms = M17_FRAME_SYMS,	// a sync opens every frame
		M17_SYNCS,
	},
	.frame_syms = M17_FRAME_SYMS,
	// The interleaver spreads every field over the whole frame: the head hook sees all of it
	.head_syms = M17_FRAME_SYMS,
	.lost_frames = 4,
	.head = rx_head,
	.rx_frame = rx_frame,
	.rx_lost = rx_lost,
};

uint32_t m17_engine_fit(const hal_air_t *air)
{
	return air_session_fit(air, &m17_air_mode);
}

// ── Receive (provider's task) ──
static void view_begin(m17_engine_t *e) { e->seq++; }
static void view_end(m17_engine_t *e) { e->seq++; }

// Symbols of the frame's first eight that differ from a sync word
static uint8_t sync_diff(const uint8_t *hard, uint16_t at, uint16_t word)
{
	uint8_t n = 0;

	for (uint8_t i = 0; i < M17_SYNC_SYMS; i++)
		n += air_sym_get(hard, (uint16_t)(at + i)) != ((word >> (14 - 2 * i)) & 3);
	return n;
}

// Whether a call with this LSF is one we play: stream voice (Codec2 3200), clear, of our CAN when one is set
static bool wanted(const m17_engine_t *e, const uint8_t *lsf, bool *can_reject)
{
	uint16_t t = (uint16_t)(lsf[M17_LSF_TYPE] << 8 | lsf[M17_LSF_TYPE + 1]);

	*can_reject = false;
	if (!(t & M17_TYPE_STREAM) || M17_TYPE_DT(t) != 2 || M17_TYPE_ENC(t) != 0)
		return false;
	if (e->cfg.rx_can != M17_CAN_ANY && M17_TYPE_CAN(t) != e->cfg.rx_can) {
		*can_reject = true;
		return false;
	}
	return true;
}

static void call_end(m17_engine_t *e)
{
	if (!e->active)
		return;
	e->active = false;
	e->lich_have = 0;
	view_begin(e);
	e->view.rx_active = false;
	e->view.rx_played = false;
	view_end(e);
	if (e->played && e->hooks.rx_end)
		e->hooks.rx_end(e->ctx);
	e->played = false;
}

// The call's LSF is known (from an LSF frame or the LICH): judge it
static void call_lsf(m17_engine_t *e, const uint8_t *lsf, bool late)
{
	bool can_reject, play = wanted(e, lsf, &can_reject);
	bool start = !e->active;

	e->active = true;
	view_begin(e);
	memcpy(e->view.rx_lsf, lsf, M17_LSF_BYTES);
	e->view.rx_have_lsf = true;
	e->view.rx_active = true;
	e->view.rx_late = late;
	e->view.rx_played = play;
	if (start)
		e->view.rx_calls++;
	if (can_reject && start)
		e->view.can_rejects++;
	view_end(e);
	if (play && !e->played) {
		e->played = true;
		if (e->hooks.rx_start)
			e->hooks.rx_start(e->ctx);
	} else if (!play && e->played) {
		e->played = false;
		if (e->hooks.rx_end)
			e->hooks.rx_end(e->ctx);
	}
}

static uint16_t rx_head(const air_frame_t *f, void *ctx)
{
	m17_engine_t *e = ctx;
	uint8_t id = f->sync_id;
	bool synced = !(f->flags & AIR_FRAME_NO_SYNC);

	e->head_kind = K_NONE;
	// The EOT marker (its pattern repeated through a whole frame) ends a call. The soft modem doesn't search for it
	// (one level nearly: nothing to take a timing from), so it comes as a frame placed by counting after the last
	// one, or on a stream sync found in it. Some senders (MMDVMHost) never set the frame number's last bit: without
	// this the call ran on into noise frames, each played as a bad one (the last syllable drawn out)
	if (e->active && sync_diff(f->hard, 0, M17_SYNC_EOT) <= 1 && sync_diff(f->hard, M17_SYNC_SYMS, M17_SYNC_EOT) <= 1) {
		e->head_kind = K_EOT;
		return M17_FRAME_SYMS;
	}
	if (!synced) {
		// Placed by counting: worth trying only inside a call (its voice frames)
		if (!e->active)
			return 0;
		e->head_kind = K_STREAM;
		return M17_FRAME_SYMS;
	}
	switch (id) {
	case SYNC_STREAM: {
		uint8_t lich[M17_LICH_BYTES];

		// Eight symbols turn up in payload and noise: a stream frame's LICH must read, but inside a call a frame
		// with a damaged LICH still carries voice the Viterbi may save
		if (m17_lich_get(f->hard, lich) == 4 || e->active) {
			e->head_kind = K_STREAM;
			return M17_FRAME_SYMS;
		}
		return 0;
	}
	case SYNC_PRE_LSF:
	case SYNC_LSF:
		// The LSF has its CRC
		if (m17_lsf_frame_get(f->hard, f->soft, &e->work, e->lich) < 0) {
			view_begin(e);
			e->view.lsf_bad++;
			view_end(e);
			return 0;
		}
		e->head_kind = K_LSF;
		return M17_FRAME_SYMS;
	case SYNC_EOT:
		// Its sync repeats through the frame: the next eight symbols confirm it
		if (sync_diff(f->hard, M17_SYNC_SYMS, M17_SYNC_EOT) > 1)
			return 0;
		e->head_kind = K_EOT;
		return M17_FRAME_SYMS;
	default:
		return 0;
	}
}

static void rx_stream(m17_engine_t *e, const air_frame_t *f)
{
	uint8_t lich[M17_LICH_BYTES], payload[M17_PAYLOAD_BYTES];
	uint16_t fn;
	int errs;

	if (m17_lich_get(f->hard, lich) == 4) {
		uint8_t n = (uint8_t)(lich[5] >> 5);

		if (n < M17_LICH_CHUNKS) {
			// A chunk that disagrees with what we hold starts the collection over (another call)
			if ((e->lich_have & (1u << n)) && memcmp(e->lich + 5 * n, lich, 5))
				e->lich_have = 0;
			memcpy(e->lich + 5 * n, lich, 5);
			e->lich_have |= (uint8_t)(1u << n);
		}
	} else {
		view_begin(e);
		e->view.lich_bad++;
		view_end(e);
	}
	if (!e->active && e->lich_have == 0x3F && m17_lsf_crc_ok(e->lich))
		call_lsf(e, e->lich, true);		// late entry
	errs = m17_stream_get(f->hard, f->soft, &e->work, &fn, payload);
	view_begin(e);
	e->view.frames++;
	if (errs > 0)
		e->view.fec_bits += (uint32_t)errs;
	view_end(e);
	if (e->recheck && e->active) {
		e->recheck = false;
		call_lsf(e, e->view.rx_lsf, e->view.rx_late);
	}
	if (e->played && e->hooks.rx_voice) {
		bool bad = errs > FEC_BAD_BITS;

		e->hooks.rx_voice(payload, bad, e->ctx);
		e->hooks.rx_voice(payload + M17_C2_BYTES, bad, e->ctx);
		view_begin(e);
		e->view.voice += 2;
		view_end(e);
	}
	if (e->active && errs <= FEC_BAD_BITS && (fn & M17_FN_LAST))
		call_end(e);
}

static void rx_frame(const air_frame_t *f, void *ctx)
{
	m17_engine_t *e = ctx;

	switch (e->head_kind) {
	case K_LSF:
		// A new LSF while a call runs is a new call (a transmission that followed at once)
		if (e->active && memcmp(e->view.rx_lsf, e->lich, M17_LSF_CRC))
			call_end(e);
		e->lich_have = 0;
		call_lsf(e, e->lich, false);
		break;
	case K_STREAM:
		rx_stream(e, f);
		break;
	case K_EOT:
		call_end(e);
		break;
	default:
		break;
	}
	e->head_kind = K_NONE;
}

static void rx_lost(void *ctx)
{
	m17_engine_t *e = ctx;

	call_end(e);
	e->lich_have = 0;
}

// ── Transmit ──
static void tx_frame(m17_engine_t *e)
{
	m17_tx_t *t = &e->tx;

	switch (t->state) {
	case TXS_PREAMBLE:
		m17_preamble_put(t->frame);
		break;
	case TXS_LSF:
		m17_lsf_frame_put(t->frame, t->lsf);
		break;
	case TXS_STREAM: {
		uint8_t lich[M17_LICH_BYTES];

		t->marked = e->tx_stop;
		m17_lich_chunk(t->lsf, (uint8_t)(t->fn % M17_LICH_CHUNKS), lich);
		m17_stream_frame_put(t->frame, lich, (uint16_t)((t->fn & M17_FN_MASK) | (t->marked ? M17_FN_LAST : 0)),
				     t->payload);
		t->fn++;
		t->nvoice = 0;
		break;
	}
	case TXS_EOT:
		m17_eot_put(t->frame);
		break;
	default:
		return;
	}
	t->ready = M17_FRAME_SYMS;
	t->sent = 0;
}

// The frame in hand is out: what comes next
static void tx_next(m17_engine_t *e)
{
	m17_tx_t *t = &e->tx;

	t->ready = t->sent = 0;
	switch (t->state) {
	case TXS_PREAMBLE: t->state = TXS_LSF; tx_frame(e); break;
	case TXS_LSF: t->state = TXS_STREAM; break;		// the stream frame waits for its voice
	case TXS_STREAM:
		if (t->marked) {
			t->state = TXS_EOT;
			tx_frame(e);
		}
		break;
	case TXS_EOT: t->state = TXS_DONE; break;
	default: break;
	}
}

static void add_voice(m17_engine_t *e, const uint8_t *c2)
{
	m17_tx_t *t = &e->tx;

	memcpy(t->payload + M17_C2_BYTES * t->nvoice, c2, M17_C2_BYTES);
	if (++t->nvoice == 2)
		tx_frame(e);
}

// Symbols to the session while its queue has room. A Codec2 frame the encoder has not made yet is waited for as
// long as the air can spare: once less than the provider's lead plus one chunk is queued, silence goes instead
static void tx_fill(void *ctx)
{
	m17_engine_t *e = ctx;
	m17_tx_t *t = &e->tx;
	const hal_air_t *air = e->session.air;
	uint16_t lead = (uint16_t)(((uint32_t)air->tx_lead_ms * M17_SYM_RATE) / 1000 + air->tx_chunk_syms);

	for (;;) {
		uint16_t n, space;

		if (t->state == TXS_DONE) {
			air_session_tx_finish(&e->session);
			return;
		}
		if (t->ready == t->sent) {
			uint8_t c2[M17_C2_BYTES];

			if (t->state != TXS_STREAM)
				return;		// (nothing else waits)
			if (e->tx_stop && t->nvoice == 0) {
				// Let go between frames: the frame before went out without the mark; one of silence carries it
				add_voice(e, m17_c2_silence);
				add_voice(e, m17_c2_silence);
				continue;
			}
			if (e->hooks.tx_voice && e->hooks.tx_voice(c2, e->ctx)) {
				add_voice(e, c2);
				continue;
			}
			if (e->tx_stop || !e->hooks.tx_voice ||
			    (air_session_tx_state(&e->session) != AIR_TX_PRIMING && air_session_tx_queued(&e->session) < lead)) {
				if (e->hooks.tx_voice && !e->tx_stop)
					e->view.tx_filler++;
				add_voice(e, m17_c2_silence);
				continue;
			}
			return;
		}
		n = (uint16_t)(t->ready - t->sent);
		space = air_session_tx_space(&e->session);
		if (!space)
			return;
		if (n > space)
			n = space;
		if (!air_session_tx(&e->session, t->frame, t->sent, n))
			return;
		t->sent = (uint16_t)(t->sent + n);
		if (t->sent == t->ready)
			tx_next(e);
	}
}

static const air_session_ops_t ops = { .tx_fill = tx_fill };

bool m17_engine_begin(m17_engine_t *e, const hal_air_t *air, const m17_engine_cfg_t *cfg,
		      const m17_engine_hooks_t *hooks, void *ctx)
{
	memset(e, 0, sizeof *e);
	e->cfg = *cfg;
	e->hooks = *hooks;
	e->ctx = ctx;
	return air_session_open(&e->session, air, &m17_air_mode, e, e->frame, e->soft, M17_FRAME_SYMS, &ops, e);
}

void m17_engine_end(m17_engine_t *e)
{
	air_session_close(&e->session);
}

void m17_engine_retuned(m17_engine_t *e)
{
	air_session_retuned(&e->session);
}

void m17_engine_set(m17_engine_t *e, const m17_engine_cfg_t *cfg)
{
	e->cfg = *cfg;
	e->recheck = true;
}

bool m17_engine_tx_prepare(m17_engine_t *e)
{
	m17_tx_t *t = &e->tx;

	if (e->cfg.tx_inhibit)
		return false;
	if (!air_session_is_open(&e->session) || !(e->session.fit & AIR_FIT_TX))
		return false;
	if (air_session_tx_state(&e->session) == AIR_TX_IDLE) {
		uint16_t type = M17_TYPE(e->cfg.tx_can);

		memset(t, 0, sizeof *t);
		e->tx_stop = false;
		memcpy(t->lsf + M17_LSF_DST, e->cfg.dst, 6);
		memcpy(t->lsf + M17_LSF_SRC, e->cfg.src, 6);
		t->lsf[M17_LSF_TYPE] = (uint8_t)(type >> 8);
		t->lsf[M17_LSF_TYPE + 1] = (uint8_t)type;
		m17_lsf_set_crc(t->lsf);
		t->state = TXS_PREAMBLE;
		tx_frame(e);
	}
	return air_session_tx_prime(&e->session);
}

bool m17_engine_tx_go(m17_engine_t *e)
{
	if (!air_session_tx_go(&e->session))
		return false;
	e->view.tx_calls++;
	return true;
}

void m17_engine_tx_stop(m17_engine_t *e)
{
	e->tx_stop = true;
}

void m17_engine_tx_abort(m17_engine_t *e)
{
	air_session_tx_abort(&e->session);
}

air_tx_state_t m17_engine_tx_state(const m17_engine_t *e)
{
	return air_session_tx_state(&e->session);
}

void m17_engine_tx_clear(m17_engine_t *e)
{
	air_session_tx_clear(&e->session);
	e->tx.state = TXS_IDLE;
}

void m17_engine_view(const m17_engine_t *e, m17_engine_view_t *out)
{
	uint8_t seq;

	do {
		seq = e->seq;
		*out = e->view;
	} while ((seq & 1) || seq != e->seq);
	out->tx = (uint8_t)air_session_tx_state(&e->session);
}
