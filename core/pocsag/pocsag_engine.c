// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// POCSAG on an air session (pocsag_engine.h)
#include "pocsag_engine.h"

#include <string.h>
#include "../air/air_syms.h"
#include "../../hal/hal_radio.h"

// A bit 1 is the lower frequency: the -3 dibit (11); a 0 the +3 one (01). Some receive paths turn the discriminator
// upside down: the inverted sync is searched for too, and its batches are read inverted
#define BIT_SYM(b)	((b) ? 3u : 1u)
enum { SYNC_UP, SYNC_INVERTED };

static void rx_frame(const air_frame_t *f, void *ctx);
static void rx_lost(void *ctx);

#define POCSAG_PROFILE(rate) { \
	.sym_rate = (rate), .levels = 2, .shape = AIR_SHAPE_NRZ, .shape_param = 0, \
	.dev_outer_hz = 4500, .timing = AIR_TIMING_CONTINUOUS, .bw = RADIO_BW_25K, \
	.sync_every_syms = POCSAG_FRAME_SYMS, .sync_any_syms = POCSAG_FRAME_SYMS, \
	.idle = 0x77,	/* 1010...: the preamble's pattern */ \
	.nsyncs = 2, \
	.sync = { \
		{ .id = SYNC_UP, .nsyms = 24, .max_errs = 2, .syms = { 0x7F, 0xF5, 0xF7, 0x5D, 0x57, 0x77 } }, \
		{ .id = SYNC_INVERTED, .nsyms = 24, .max_errs = 2, .syms = { 0xD5, 0x5F, 0x5D, 0xF7, 0xFD, 0xDD } }, \
	}, \
}

const air_mode_t pocsag_mode_1200 = {
	.name = "POCSAG1200", .profile = POCSAG_PROFILE(1200), .frame_syms = POCSAG_FRAME_SYMS,
	.lost_frames = 1,	// a transmission's batches follow without a gap: a missing sync is its end
	.rx_frame = rx_frame, .rx_lost = rx_lost,
};

const air_mode_t pocsag_mode_2400 = {
	.name = "POCSAG2400", .profile = POCSAG_PROFILE(2400), .frame_syms = POCSAG_FRAME_SYMS,
	.lost_frames = 1,
	.rx_frame = rx_frame, .rx_lost = rx_lost,
};

const air_mode_t *pocsag_engine_mode(uint16_t baud)
{
	return baud == 1200 ? &pocsag_mode_1200 : baud == 2400 ? &pocsag_mode_2400 : NULL;
}

uint32_t pocsag_engine_fit(const hal_air_t *air, uint16_t baud)
{
	const air_mode_t *m = pocsag_engine_mode(baud);

	return m != NULL ? air_session_fit(air, m) : 0;
}

// ── Receive (provider's task) ──
static void page_cb(const pocsag_page_t *p, void *ctx)
{
	pocsag_engine_t *e = ctx;

	if (e->hooks.rx_page)
		e->hooks.rx_page(p, e->ctx);
}

static void rx_frame(const air_frame_t *f, void *ctx)
{
	pocsag_engine_t *e = ctx;
	uint32_t words[POCSAG_BATCH_WORDS];
	bool inv = f->sync_id == SYNC_INVERTED;

	// A batch is whole in the buffer (the mode's frame is the buffer's size): anything else is not one
	if (f->offset != 0 || f->nsyms < POCSAG_FRAME_SYMS || (f->flags & (AIR_FRAME_MORE | AIR_FRAME_HEAD)))
		return;
	if (inv && !(f->flags & AIR_FRAME_NO_SYNC))
		e->rx_inverted++;
	for (unsigned w = 0; w < POCSAG_BATCH_WORDS; w++) {
		uint32_t v = 0;

		for (unsigned b = 0; b < 32; b++) {
			uint8_t s = air_sym_get(f->hard, (uint16_t)(32u + 32u * w + b));
			v = v << 1 | (uint32_t)((s == 3u || s == 2u) ^ inv);	// the negative symbols are 1
		}
		words[w] = v;
	}
	pocsag_rx_batch(&e->rx, words);
}

static void rx_lost(void *ctx)
{
	pocsag_engine_t *e = ctx;

	pocsag_rx_end(&e->rx);
}

// ── Transmit ──
static uint8_t tx_sym(const pocsag_engine_t *e, uint32_t k)
{
	if (k < POCSAG_PREAMBLE_BITS)
		return (uint8_t)BIT_SYM(!(k & 1u));	// 1010...
	k -= POCSAG_PREAMBLE_BITS;
	return (uint8_t)BIT_SYM((e->words[k / 32u] >> (31u - k % 32u)) & 1u);
}

static void tx_fill(void *ctx)
{
	pocsag_engine_t *e = ctx;
	uint8_t chunk[64 / 4];

	for (;;) {
		uint16_t space = air_session_tx_space(&e->session), n;

		if (e->tx_bit >= e->tx_bits) {
			air_session_tx_finish(&e->session);
			return;
		}
		if (!space)
			return;
		n = (uint16_t)(e->tx_bits - e->tx_bit < 64u ? e->tx_bits - e->tx_bit : 64u);
		if (n > space)
			n = space;
		memset(chunk, 0, sizeof chunk);
		for (uint16_t i = 0; i < n; i++)
			air_sym_put(chunk, i, tx_sym(e, e->tx_bit + i));
		if (!air_session_tx(&e->session, chunk, 0, n))
			return;
		e->tx_bit += n;
	}
}

static const air_session_ops_t ops = { .tx_fill = tx_fill };

bool pocsag_engine_begin(pocsag_engine_t *e, const hal_air_t *air, uint16_t baud, const pocsag_engine_hooks_t *hooks,
			 void *ctx)
{
	memset(e, 0, sizeof *e);
	e->mode = pocsag_engine_mode(baud);
	if (e->mode == NULL || !(air_session_fit(air, e->mode) & AIR_FIT_RX))
		return false;
	e->hooks = *hooks;
	e->ctx = ctx;
	pocsag_rx_init(&e->rx, page_cb, e);
	return air_session_open(&e->session, air, e->mode, e, e->frame, NULL, POCSAG_FRAME_SYMS, &ops, e);
}

void pocsag_engine_end(pocsag_engine_t *e)
{
	air_session_close(&e->session);
}

void pocsag_engine_retuned(pocsag_engine_t *e)
{
	air_session_retuned(&e->session);
}

bool pocsag_engine_tx_prepare(pocsag_engine_t *e, const pocsag_page_t *pages, unsigned n)
{
	size_t nw;

	if (!air_session_is_open(&e->session) || !(e->session.fit & AIR_FIT_TX) ||
	    air_session_tx_state(&e->session) != AIR_TX_IDLE || n == 0)
		return false;
	for (unsigned i = 0; i < n; i++)
		if (pages[i].ric > POCSAG_RIC_MAX || pages[i].fn_bits > 3u)
			return false;
	nw = pocsag_encode(pages, n, e->words, POCSAG_TX_WORDS_MAX);
	if (nw == 0)
		return false;
	e->nwords = (uint16_t)nw;
	e->tx_bit = 0;
	e->tx_bits = POCSAG_PREAMBLE_BITS + 32u * (uint32_t)nw;
	return air_session_tx_prime(&e->session);
}

bool pocsag_engine_tx_go(pocsag_engine_t *e)
{
	if (!air_session_tx_go(&e->session))
		return false;
	e->tx_pages++;
	return true;
}

void pocsag_engine_tx_abort(pocsag_engine_t *e)
{
	air_session_tx_abort(&e->session);
}

air_tx_state_t pocsag_engine_tx_state(const pocsag_engine_t *e)
{
	return air_session_tx_state(&e->session);
}

void pocsag_engine_tx_clear(pocsag_engine_t *e)
{
	air_session_tx_clear(&e->session);
}
