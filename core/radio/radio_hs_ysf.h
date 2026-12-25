// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The YSF hotspot's air session, the radio core's side (docs/spec/mmdvm-protocol.md 2.15): YSF on the board's air
// interface (core/air/air_session.h) in the DMR modem's place, between the provider and the hotspot's engine
// (core/hotspot/hotspotYsf.h). What the framer cuts goes to the engine as it is; what the engine gives goes on air as
// it is. radio_sm.c opens and closes it and keys the transmitter; nothing here keys it.
//
// Threads as air_session.h: the radio task calls everything not marked otherwise; the receive hooks and, once a
// transmission runs, tx_fill (and the engine's hotspot_ysf_air_tx_next inside it) run in the provider's task.
#ifndef RADIO_HS_YSF_H
#define RADIO_HS_YSF_H

#include <stdbool.h>
#include <stdint.h>
#include "config.h"
#include "hotspot/hotspotYsf.h"

// A refused open is tried again this often while the session should be open (radio_sm.c)
#define RADIO_HS_YSF_REOPEN_MS	500
// A transmission still keyed this long after its keying is cut (radio_sm.c): the engine's time limit plus 5 s. The
// engine counts its frames only as the provider asks for them, so a provider that stops asking never reaches it
#define RADIO_HS_YSF_TX_MAX_MS	((uint32_t)HS_YSF_TX_MAX_FRAMES * 100u + 5000u)

typedef struct {
	uint32_t open_fails;	// opens refused: no memory, no fit for YSF receive and transmit, the provider said no
	uint32_t sent, unsent;	// keys answered (hotspot_ysf_air_tx_done): went on air / refused, failed or cut
} radio_hs_ysf_stats_t;

bool radio_hs_ysf_can(void);		// board.air fits ysf_air_mode with AIR_FIT_RX and AIR_FIT_TX (any task)
// The session on board.air (tuned, in its digital mode, the DMR modem stopped), its memory from
// radio_air_idle_mem; false: refused (counted)
bool radio_hs_ysf_open(void);
void radio_hs_ysf_close(void);		// a transmission is aborted; the provider calls nothing after it
// Closed, and the memory free for the channel's air modes: before hotspot mode or the YSF session ends
void radio_hs_ysf_release(void);
bool radio_hs_ysf_is_open(void);	// any task
void radio_hs_ysf_retuned(void);	// after a retune: the receiver and the framer start over

// Transmit, as air_session.h: prime (the engine's preamble and first frame queued), hal_radio_t.tx(), go; abort stops
// at once; at AIR_TX_DONE the transmitter goes off, then clear
bool radio_hs_ysf_prime(void);
bool radio_hs_ysf_go(void);
// Primed but not begun (tx() or go refused): the transmit side idle again at once, whatever the provider does with a
// transmission it never began (the session is opened again; refused: closed, counted, tried again)
void radio_hs_ysf_unprime(void);
void radio_hs_ysf_abort(void);
uint8_t radio_hs_ysf_tx_state(void);	// air_tx_state_t; AIR_TX_IDLE while closed
bool radio_hs_ysf_tx_failed(void);	// at AIR_TX_DONE (its acquire orders the provider's tx_fill before what follows)
void radio_hs_ysf_tx_clear(void);

// The answer to a ysf_key (hotspot_ysf_air_tx_done), counted. Every key gets exactly one
void radio_hs_ysf_done(bool sent);
void radio_hs_ysf_get_stats(radio_hs_ysf_stats_t *out);

#endif
