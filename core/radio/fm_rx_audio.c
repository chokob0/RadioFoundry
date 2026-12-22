// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// FM receive audio for a decoder in the radio task (fm_rx_audio.h)
#include "config.h"
#if CONFIG_APRS_RX
#include <string.h>
#include "board.h"
#include "radio/fm_rx_audio.h"
#include "usbaudio/audio_mux.h"

static uint8_t holder;

static bool by_board(void)
{
	const hal_afsk_t *h = board.afsk;
	return h != NULL && h->rx_start != NULL && h->rx_read != NULL;
}

bool fm_rx_audio_can(void)
{
	return by_board() ||
	       (board.audio != NULL && board.audio_tap != NULL && (board.audio_tap->caps & AUDIO_TAP_FM_RX) != 0);
}

uint32_t fm_rx_audio_rate(void)
{
	return by_board() ? board.afsk->rx_rate_hz : 8000u;
}

bool fm_rx_audio_start(uint8_t user)
{
	// Its own holder may start it again (a user that reset its state without stopping): as a start from nothing
	if (user == 0 || (holder != 0 && holder != user) || !fm_rx_audio_can())
		return false;
	if (by_board()) {
		if (!board.afsk->rx_start())
			return false;
	} else {
		audio_mux_aprs_rx(true);
	}
	holder = user;
	return true;
}

void fm_rx_audio_stop(uint8_t user)
{
	if (holder == 0 || holder != user)
		return;
	if (by_board()) {
		if (board.afsk->rx_stop != NULL)
			board.afsk->rx_stop();
	} else {
		audio_mux_aprs_rx(false);
	}
	holder = 0;
}

uint8_t fm_rx_audio_user(void)
{
	return holder;
}

size_t fm_rx_audio_read(int16_t *buf, size_t max)
{
	if (holder == 0 || max == 0)
		return 0;
	if (by_board())
		return board.afsk->rx_read(buf, (uint16_t)(max > 0xFFFFu ? 0xFFFFu : max));
	// The stream's ring is read in place: copied out, the writer gets the space back at once
	const int16_t *pcm;
	uint32_t k = audio_mux_aprs_peek(&pcm);

	k = k < max ? k : (uint32_t)max;
	if (k != 0) {
		memcpy(buf, pcm, k * sizeof(int16_t));
		audio_mux_aprs_consume(k);
	}
	return k;
}
#endif
