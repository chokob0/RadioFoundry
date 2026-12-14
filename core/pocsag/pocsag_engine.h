// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// POCSAG paging on a channel (pocsag.h) over an air interface session (core/air/air_session.h): receives the batches
// of every transmission at the channel's rate and hands each page to a hook; sends pages when the owner says so.
// Two-level FSK, 4.5 kHz deviation, a bit 1 below the carrier (ITU-R M.584 annex 1, 3). No RTOS call: the owner's
// task and the provider's task use it as air_session.h describes.
#ifndef RFOUNDRY_POCSAG_ENGINE_H
#define RFOUNDRY_POCSAG_ENGINE_H

#include "pocsag.h"
#include "../air/air_session.h"

#define POCSAG_FRAME_SYMS	(32u + 32u * POCSAG_BATCH_WORDS)	// a sync and its batch: 544 bits
#define POCSAG_TX_WORDS_MAX	(4u * (1u + POCSAG_BATCH_WORDS))	// one page of POCSAG_TEXT_MAX characters fits

extern const air_mode_t pocsag_mode_1200, pocsag_mode_2400;
const air_mode_t *pocsag_engine_mode(uint16_t baud);	// 1200 or 2400; NULL for any other rate
uint32_t pocsag_engine_fit(const hal_air_t *air, uint16_t baud);

typedef struct {
	// A page was received (provider's task). Every page on the channel: the owner filters by RIC
	void (*rx_page)(const pocsag_page_t *p, void *ctx);
} pocsag_engine_hooks_t;

typedef struct {
	air_session_t session;
	const air_mode_t *mode;
	pocsag_rx_t rx;
	pocsag_engine_hooks_t hooks;
	void *ctx;
	// What is being sent: the preamble, then words[] most significant bit first
	uint32_t words[POCSAG_TX_WORDS_MAX];
	uint16_t nwords;
	uint32_t tx_bit, tx_bits;	// the next bit and how many in all
	uint32_t tx_pages, rx_inverted;	// counts; batches heard with the sync upside down
	uint8_t frame[POCSAG_FRAME_SYMS / 4];
} pocsag_engine_t;

bool pocsag_engine_begin(pocsag_engine_t *e, const hal_air_t *air, uint16_t baud, const pocsag_engine_hooks_t *hooks,
			 void *ctx);
void pocsag_engine_end(pocsag_engine_t *e);
void pocsag_engine_retuned(pocsag_engine_t *e);
// Transmit, owner's task: queue the pages and prime (false: no TX here, nothing fits, or busy); then the owner keys
// the transmitter and calls go. The transmission ends by itself: AIR_TX_DONE, then tx_clear after tx_off
bool pocsag_engine_tx_prepare(pocsag_engine_t *e, const pocsag_page_t *pages, unsigned n);
bool pocsag_engine_tx_go(pocsag_engine_t *e);
void pocsag_engine_tx_abort(pocsag_engine_t *e);
air_tx_state_t pocsag_engine_tx_state(const pocsag_engine_t *e);
void pocsag_engine_tx_clear(pocsag_engine_t *e);

#endif
