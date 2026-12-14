// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// D-STAR DV voice on the VFO or a D-STAR channel, the radio core's side: the engine (core/dstar/dv_engine.h, lyra's)
// and its voice path on the 2400 bit/s MBE codec (core/dstar/dstarVoice.h) in the memory they run in, and a compact
// view for the radio view. radio_sm.c decides when D-STAR runs and keys the transmitter (radio_air.h), as for M17.
//
// The header: MY is the M17 callsign setting, or the codeplug's radio name when not set; a D-STAR channel's tag gives
// UR, RPT1 and RPT2 (core/dstar/dstar_codeplug.h); the VFO sends CQCQCQ direct (simplex).
#ifndef RADIO_DSTAR_H
#define RADIO_DSTAR_H

#include <stdbool.h>
#include <stdint.h>
#include "config.h"
#include "codeplug/codeplug.h"

#define RADIO_DSTAR_ON		0x01u
#define RADIO_DSTAR_RX		0x02u
#define RADIO_DSTAR_PLAYED	0x04u
#define RADIO_DSTAR_NO_SRC	0x10u	// no valid MY callsign: PTT refused

typedef struct {
	uint8_t flags;		// RADIO_DSTAR_*
	uint8_t tx;		// air_tx_state_t
	uint16_t fit;		// AIR_FIT_* of the provider, 0: nothing
	char src[9];		// the call heard now, or the last one (MY)
	char tx_ur[9];		// where PTT goes (UR)
} radio_dstar_view_t;

typedef struct {
	uint32_t begins, begin_fails, rx_calls, tx_calls;
	uint32_t rx_chunks, tx_underruns, tx_syms;
} radio_dstar_stats_t;

#if CONFIG_DSTAR
#include "radio/radio_air.h"
#include "hal_audio.h"
#include "dstar/dv_engine.h"
#include "dstar/dstarVoice.h"

// What D-STAR runs in (lent by P25's idle memory where there is one)
typedef struct {
	dstar_engine_t eng;
	dstar_voice_mem_t voice;
} radio_dstar_mem_t;

extern const radio_air_ops_t radio_dstar_air;
void radio_dstar_init(const hal_audio_t *audio);
bool radio_dstar_fits(void);
// A D-STAR channel from the codeplug (its kind): the radio core's mode, 12.5 kHz. False: not one, or not on this board
bool radio_dstar_take(channel_t *ch);
bool radio_dstar_begin(const channel_t *ch, uint16_t number);
void radio_dstar_end(void);
bool radio_dstar_running(void);
void radio_dstar_retuned(void);
bool radio_dstar_poll(radio_dstar_view_t *v);
void radio_dstar_stats(radio_dstar_stats_t *out);
#endif

#endif
