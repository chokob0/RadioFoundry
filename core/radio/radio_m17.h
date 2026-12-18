// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 M17Forge contributors
// M17 stream voice on the VFO, a stored M17 channel (its own CAN and destination) or a channel whose mode was changed
// to M17, the radio core's side: the engine
// (core/m17/m17_engine.h) and its Codec2 voice path (m17Voice.h) on the memory they run in, the settings, and a compact
// view for the radio view. radio_sm.c decides when M17 runs and keys the transmitter (radio_air.h).
//
// The settings are RAM only, reset at start-up (the debug link changes them): our callsign (the codeplug's radio name
// when not set), the destination, and the channel access numbers.
#ifndef RADIO_M17_H
#define RADIO_M17_H

#include <stdbool.h>
#include <stdint.h>

#include "config.h"
#include "codeplug/codeplug.h"

#define RADIO_M17_CS_LEN	9

typedef struct {
	char src[RADIO_M17_CS_LEN + 1];	// "": the codeplug's radio name
	char dst[RADIO_M17_CS_LEN + 1];	// "@ALL", a callsign, or a reflector command such as "M17-213 A"
	uint8_t tx_can;			// 0-15
	uint8_t rx_can;			// 0-15, 0xFF: every call
} radio_m17_settings_t;

#define RADIO_M17_ON		0x01u
#define RADIO_M17_RX		0x02u
#define RADIO_M17_PLAYED	0x04u
#define RADIO_M17_LATE		0x08u
#define RADIO_M17_NO_SRC	0x10u	// no valid source callsign: PTT refused

typedef struct {
	uint8_t flags;		// RADIO_M17_*
	uint8_t tx;		// air_tx_state_t
	uint8_t can;		// of the call heard
	uint16_t fit;		// AIR_FIT_* of the provider, 0: nothing
	char src[RADIO_M17_CS_LEN + 1];	// the call heard now, or the last one
	char dst[RADIO_M17_CS_LEN + 1];
	char tx_dst[RADIO_M17_CS_LEN + 1];	// where PTT goes (a stored channel's, else the settings')
} radio_m17_view_t;

typedef struct {
	uint32_t rx_calls, tx_calls, tx_filler;
	uint32_t frames, lsf_bad, lich_bad, fec_bits, voice, can_rejects;
	uint32_t rx_chunks, tx_underruns, tx_syms;
	uint32_t begins, begin_fails;
} radio_m17_stats_t;

#if CONFIG_M17
#include "radio/radio_air.h"
#include "m17/m17_engine.h"
#include "m17/m17Voice.h"

// What M17 runs in (lent by P25's idle memory where there is one)
typedef struct {
	m17_engine_t eng;
	m17_voice_mem_t voice;
} radio_m17_mem_t;

extern const radio_air_ops_t radio_m17_air;
// The platform's: memory idle while M17 runs that Codec2 may use (radio task; a weak default lends nothing), and its
// return when M17 ends
void radio_m17_lend(m17_voice_region_t out[M17_VOICE_REGIONS]);
void radio_m17_unlend(void);
void radio_m17_init(const hal_audio_t *audio);
bool radio_m17_fits(void);
// A stored channel of kind M17 (m17_codeplug.h) the board can run, outside the listen-only bands: it becomes the mode
bool radio_m17_take(channel_t *ch);
void radio_m17_settings(radio_m17_settings_t *out);
// Any task (the debug link's): taken by the engine at the radio task's next poll, not while transmitting
void radio_m17_set_settings(const radio_m17_settings_t *s);
bool radio_m17_begin(const channel_t *ch, uint16_t number);
void radio_m17_end(void);
bool radio_m17_running(void);
// Running without a valid source callsign: PTT is refused for it
bool radio_m17_no_call(void);
void radio_m17_retuned(void);
bool radio_m17_poll(radio_m17_view_t *v);
void radio_m17_stats(radio_m17_stats_t *out);
void radio_m17_reset_stats(void);
#endif

#endif
