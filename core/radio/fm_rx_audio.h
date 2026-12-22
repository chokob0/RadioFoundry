// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// FM receive audio for a decoder in the radio task (APRS, SSTV): the board's own AFSK receive path (board.afsk->rx_*),
// else FM receive audio on the shared PCM stream (boards whose audio tap has AUDIO_TAP_FM_RX: 8 kHz, audio_mux.h).
// One user at a time: a start while another holds it fails. Built with CONFIG_APRS_RX
#ifndef FM_RX_AUDIO_H
#define FM_RX_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The board has a way to sample FM receive audio
bool fm_rx_audio_can(void);
// Its sample rate (Hz)
uint32_t fm_rx_audio_rate(void);
// Take it for user (any nonzero tag); false when the board refused or another user holds it (its holder may start
// it again)
bool fm_rx_audio_start(uint8_t user);
// Give it back (only its holder can)
void fm_rx_audio_stop(uint8_t user);
// Who holds it, 0 nobody
uint8_t fm_rx_audio_user(void);
// Up to max samples received since the last call, 0 when none
size_t fm_rx_audio_read(int16_t *buf, size_t max);

#define FM_RX_AUDIO_APRS	1u
#define FM_RX_AUDIO_SSTV	2u

#endif
