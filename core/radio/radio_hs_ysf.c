// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The YSF hotspot's air session (radio_hs_ysf.h)
#include "config.h"
#if CONFIG_HOTSPOT_YSF	// the whole file
#include <stddef.h>
#include <string.h>
#include "board.h"
#include "radio/radio_hs_ysf.h"
#include "radio/radio_air.h"
#include "air/air_session.h"
#include "hotspot/hotspotYsf.h"
#include "ysf/ysf_rx.h"
#include "radio/radio_air_mem.h"
#include "hal_time.h"

typedef struct {
	hotspot_ysf_mem_t queues;		// the engine's (hotspot_ysf_give), for the whole session
	air_session_t session;			// from here on: set up again at each open
	air_mode_t mode;			// ysf_air_mode with the hooks below
	uint8_t frame[YSF_FRAME_BYTES];		// the framer's frame buffer ...
	int8_t soft[YSF_FRAME_DIBITS];		// ... and its soft values
	uint8_t tx_frame[YSF_FRAME_BYTES];	// the frame going out (the provider's task once it runs) ...
	uint16_t tx_at;				// ... and its next symbol; YSF_FRAME_DIBITS: the next frame is due
} hs_ysf_mem_t;

// In the memory the channel air modes share (radio_air_idle_mem), so no RAM of its own: no air engine runs in hotspot
// mode. hotspot_enter stops a channel's engine before the hotspot has the radio, and radio_sm.c's air_begin, where a
// channel's engine starts, refuses while sm->hotspot. radio_hs_ysf_release gives it back before that ends
static hs_ysf_mem_t *given;		// the engine has its queues in it
static hs_ysf_mem_t *volatile m;	// while open
static radio_hs_ysf_stats_t stats;

// ── Receive (provider's task): every frame the framer cuts goes up as it is, and its loss ──
static void on_frame(const air_frame_t *f, void *ctx)
{
	(void)ctx;
	if (f->nsyms == YSF_FRAME_DIBITS)
		hotspot_ysf_air_rx(f->hard, f->rssi_dbm);
}

static void on_lost(void *ctx)
{
	(void)ctx;
	hotspot_ysf_air_lost();
}

// ── Transmit: the engine's frames into the provider's queue, in pieces as it has room ──
// The radio task's while it primes, then the provider's. hotspot_ysf_air_tx_next is asked only here, and never after
// the transmission's end: air_session calls tx_fill only while priming or AIR_TX_ON, and not at all once
// air_session_tx_finish was called. The engine's answer (radio_hs_ysf_done) waits for AIR_TX_DONE or the close
static void tx_fill(void *ctx)
{
	hs_ysf_mem_t *h = ctx;

	for (;;) {
		uint16_t n = air_session_tx_space(&h->session);

		if (n == 0)
			return;
		if (h->tx_at >= YSF_FRAME_DIBITS) {
			if (hotspot_ysf_air_tx_next(h->tx_frame) == HS_YSF_TX_END) {
				air_session_tx_finish(&h->session);
				return;
			}
			h->tx_at = 0;
		}
		if (n > YSF_FRAME_DIBITS - h->tx_at)
			n = (uint16_t)(YSF_FRAME_DIBITS - h->tx_at);
		if (!air_session_tx(&h->session, h->tx_frame, h->tx_at, n))
			return;
		h->tx_at = (uint16_t)(h->tx_at + n);
	}
}

static const air_session_ops_t ops = { .tx_fill = tx_fill };

bool radio_hs_ysf_can(void)
{
	uint32_t need = AIR_FIT_RX | AIR_FIT_TX;

	return (air_session_fit(board.air, &ysf_air_mode) & need) == need;
}

// The block, with the engine's queues given to it at a session's first open
static hs_ysf_mem_t *mem_get(void)
{
	size_t len = 0;
	void *p;

	if (given != NULL)
		return given;
	p = radio_air_idle_mem(&len);
	if (p == NULL || len < sizeof(hs_ysf_mem_t) || ((uintptr_t)p & 7u) != 0)
		return NULL;
	given = p;
	hotspot_ysf_give(&given->queues);
	return given;
}

bool radio_hs_ysf_open(void)
{
	hs_ysf_mem_t *h;

	radio_hs_ysf_close();
	h = mem_get();
	if (h == NULL || !radio_hs_ysf_can()) {
		stats.open_fails++;
		return false;
	}
	memset(&h->session, 0, sizeof(*h) - offsetof(hs_ysf_mem_t, session));
	h->mode = ysf_air_mode;
	h->mode.rx_frame = on_frame;
	h->mode.rx_lost = on_lost;
	h->tx_at = YSF_FRAME_DIBITS;
	if (!air_session_open(&h->session, board.air, &h->mode, h, h->frame, h->soft, YSF_FRAME_DIBITS, &ops, h)) {
		stats.open_fails++;
		return false;
	}
	m = h;
	return true;
}

void radio_hs_ysf_close(void)
{
	hs_ysf_mem_t *h = m;

	if (h == NULL)
		return;
	air_session_close(&h->session);
	m = NULL;
}

void radio_hs_ysf_release(void)
{
	radio_hs_ysf_close();
	if (given == NULL)
		return;
	while (!hotspot_ysf_take())
		hal_delay_ms(1);		// the host link task ends its copy
	given = NULL;
}

bool radio_hs_ysf_is_open(void)
{
	return m != NULL;
}

void radio_hs_ysf_retuned(void)
{
	hs_ysf_mem_t *h = m;

	if (h != NULL)
		air_session_retuned(&h->session);
}

bool radio_hs_ysf_prime(void)
{
	hs_ysf_mem_t *h = m;

	if (h == NULL)
		return false;
	if (air_session_tx_state(&h->session) == AIR_TX_IDLE)
		h->tx_at = YSF_FRAME_DIBITS;	// the engine's first frame (its preamble) is asked for at once
	return air_session_tx_prime(&h->session);
}

bool radio_hs_ysf_go(void)
{
	hs_ysf_mem_t *h = m;

	return h != NULL && air_session_tx_go(&h->session);
}

// A provider may send no AIR_EV_TX_DONE for a transmission it never began (it only drops its queue) or send it later
// (at its next poll), and a refused tx_begin leaves the chunks queued. The session opened again drops all of it at
// once: no event of the old one comes after the close (hal_air_t.close)
void radio_hs_ysf_unprime(void)
{
	hs_ysf_mem_t *h = m;

	if (h != NULL && air_session_tx_state(&h->session) != AIR_TX_IDLE)
		(void)radio_hs_ysf_open();
}

void radio_hs_ysf_abort(void)
{
	hs_ysf_mem_t *h = m;

	if (h != NULL)
		air_session_tx_abort(&h->session);
}

uint8_t radio_hs_ysf_tx_state(void)
{
	hs_ysf_mem_t *h = m;

	return h != NULL ? (uint8_t)air_session_tx_state(&h->session) : (uint8_t)AIR_TX_IDLE;
}

bool radio_hs_ysf_tx_failed(void)
{
	hs_ysf_mem_t *h = m;

	return h != NULL && air_session_tx_failed(&h->session);
}

void radio_hs_ysf_tx_clear(void)
{
	hs_ysf_mem_t *h = m;

	if (h != NULL)
		air_session_tx_clear(&h->session);
}

// The radio task's, or the host link task's for a key whose post was lost: one key is outstanding at a time, and the
// engine reads this answer (acquire) before it asks again, so the two never count at once
void radio_hs_ysf_done(bool sent)
{
	if (sent)
		stats.sent++;
	else
		stats.unsent++;
	hotspot_ysf_air_tx_done(sent);
}

void radio_hs_ysf_get_stats(radio_hs_ysf_stats_t *out)
{
	*out = stats;
}

#endif	// CONFIG_HOTSPOT_YSF
