// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// POCSAG on a channel, the radio core's side (radio_pocsag.h)
#include "config.h"
#if CONFIG_POCSAG	// the whole file
#include <string.h>
#include "board.h"
#include "radio/radio_pocsag.h"
#include "radio/radio_bands.h"
#include "pocsag/pocsag_engine.h"
#include "codeplug/codeplug_modes.h"
#include "dmr/dmrDataService.h"

#define RING	4u		// pages between the provider's task and the radio core's: a batch holds at most 8 addresses,
				// and the radio core drains every tick
#define RX_HOLD_MS	1000u

// While running: the DMR vocoder's state block, which it lends while no DMR voice runs (hal_vocoder_t.lend; an air
// mode runs with the DMR stack stopped), so POCSAG costs no RAM of its own for the engine
static pocsag_engine_t *eng;
static uint32_t own_ric;		// 0: every page heard
static pocsag_page_t ring[RING];
static volatile uint8_t ring_w, ring_r;	// written by the provider's task / the radio core's
static volatile uint32_t ring_lost;
_Static_assert(POCSAG_PAGE_TEXT_MAX == POCSAG_TEXT_MAX && POCSAG_PAGE_RIC_MAX == POCSAG_RIC_MAX, "radio_pocsag.h");
static char req_text[POCSAG_TEXT_MAX + 1];
static pocsag_page_t staged;
static bool have_staged;
static uint32_t rx_ms;
static bool rx_shown;

bool radio_pocsag_fits(void)
{
	return board.air != NULL && (pocsag_engine_fit(board.air, 1200) & AIR_FIT_RX) != 0;
}

bool radio_pocsag_take(channel_t *ch)
{
	if (ch->kind != CODEPLUG_KIND_POCSAG || !radio_pocsag_fits() || radio_listen_band(ch->rx_hz))
		return false;
	ch->mode = RADIO_MODE_POCSAG;
	ch->bw = RADIO_BW_25K;
	ch->tx_hz = ch->rx_hz;		// simplex
	return true;
}

bool radio_pocsag_running(void)
{
	return eng != NULL;
}

// Provider's task: a page for us (or every page, RIC 0) into the ring; tone-only alerts carry no text for the inbox
static void on_page(const pocsag_page_t *p, void *ctx)
{
	uint8_t w = ring_w;

	(void)ctx;
	if ((own_ric != 0 && p->ric != own_ric) || p->len == 0)
		return;
	if ((uint8_t)(w - ring_r) >= RING) {
		ring_lost++;
		return;
	}
	ring[w % RING] = *p;
	ring_w = (uint8_t)(w + 1u);
}

bool radio_pocsag_begin(const channel_t *ch, uint16_t number)
{
	static const pocsag_engine_hooks_t hooks = { .rx_page = on_page };

	radio_pocsag_end();
	(void)number;
	// The channel's own ID is its RIC (channel-modes.md: the stand-in record's DMR ID field)
	own_ric = ch->dmr_id <= POCSAG_RIC_MAX ? ch->dmr_id : 0u;
	ring_w = ring_r = 0;
	have_staged = false;
	size_t len = 0;
	void *m = board.vocoder != NULL && board.vocoder->lend != NULL ? board.vocoder->lend(&len) : NULL;
	if (m == NULL || len < sizeof(pocsag_engine_t) || ((uintptr_t)m & 3u) != 0)
		return false;
	pocsag_engine_t *e = m;
	memset(e, 0, sizeof *e);
	if (!pocsag_engine_begin(e, board.air, 1200, &hooks, NULL))
		return false;
	eng = e;
	return true;
}

void radio_pocsag_end(void)
{
	if (eng != NULL)
		pocsag_engine_end(eng);
	eng = NULL;			// the memory goes back (a lending vocoder rebuilds its state at its next call)
	have_staged = false;
}

bool radio_pocsag_poll(radio_pocsag_view_t *v, uint32_t now_ms)
{
	bool changed = false;

	while (ring_r != ring_w) {
		const pocsag_page_t *p = &ring[ring_r % RING];

		// The sender is the pager address: the inbox shows the number
		dmrDataServiceInboxAdd(p->ric, own_ric, false, p->text);
		v->pages++;
		v->last_ric = p->ric;
		ring_r = (uint8_t)(ring_r + 1u);
		rx_ms = now_ms != 0 ? now_ms : 1;
		changed = true;
	}
	bool rx = rx_ms != 0 && now_ms - rx_ms < RX_HOLD_MS;
	if (rx != rx_shown || v->rx != rx) {
		rx_shown = rx;
		v->rx = rx;
		changed = true;
	}
	return changed;
}

bool radio_pocsag_stage(uint32_t ric, const char *text)
{
	size_t n = strlen(text);

	if (eng == NULL || !(eng->session.fit & AIR_FIT_TX) || ric > POCSAG_RIC_MAX)
		return false;
	memset(&staged, 0, sizeof staged);
	staged.ric = ric;
	staged.fn_bits = 3;		// alphanumeric (the usual convention, pocsag.h)
	staged.type = POCSAG_ALPHA;
	staged.len = (uint8_t)(n < POCSAG_TEXT_MAX ? n : POCSAG_TEXT_MAX);
	memcpy(staged.text, text, staged.len);
	have_staged = true;
	return true;
}

void radio_pocsag_set_text(const char *text)
{
	strncpy(req_text, text, POCSAG_TEXT_MAX);
	req_text[POCSAG_TEXT_MAX] = '\0';
}

const char *radio_pocsag_text(void)
{
	return req_text;
}

// ── The radio core's transmit side (radio_air.h) ──
static bool p_no_tx(void)
{
	return eng != NULL && !(eng->session.fit & AIR_FIT_TX);
}

static bool p_tx_prepare(void)
{
	// Only a staged page goes out: PTT on the channel has nothing to send
	if (eng == NULL || !have_staged)
		return false;
	have_staged = false;
	return pocsag_engine_tx_prepare(eng, &staged, 1);
}

static bool p_tx_go(void)
{
	return eng != NULL && pocsag_engine_tx_go(eng);
}

static void p_tx_stop(void)
{
	// A page is sent whole: it ends by itself
}

static void p_tx_abort(void)
{
	if (eng != NULL)
		pocsag_engine_tx_abort(eng);
}

static uint8_t p_tx_state(void)
{
	return eng != NULL ? (uint8_t)pocsag_engine_tx_state(eng) : (uint8_t)AIR_TX_IDLE;
}

static void p_tx_clear(void)
{
	if (eng != NULL)
		pocsag_engine_tx_clear(eng);
}

const radio_air_ops_t radio_pocsag_air = {
	radio_pocsag_running, p_no_tx, p_tx_prepare, p_tx_go, p_tx_stop, p_tx_abort, p_tx_state, p_tx_clear,
};

#endif	// CONFIG_POCSAG
