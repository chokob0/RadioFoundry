// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// D-STAR on the VFO or a channel, the radio core's side (radio_dstar.h). The engine, the header's routing and the
// callsign rules are lyra's (core/dstar, her radio_dstar.c); the voice path runs the 2400 bit/s MBE codec
// (dstarVoice.h) and the memory is P25's idle block, as M17's (radio_m17.c).
#include "config.h"
#if CONFIG_DSTAR	// the whole file
#include <stddef.h>
#include <string.h>
#include "board.h"
#include "radio/radio_dstar.h"
#include "settings/settings.h"
#include "hal_time.h"
#include "dstar/dstar_codeplug.h"
#include "radio/radio_bands.h"
#if CONFIG_P25 && !defined(HAL_VOCODER_LEND_BYTES)
#include "radio/radio_p25.h"
#define DSTAR_MEM_SHARED	1	// P25's memory is idle while D-STAR runs, and made large enough for it (radio_p25.c)
#else
#define DSTAR_MEM_SHARED	0
static radio_dstar_mem_t own_mem;
#endif

// A simplex receiver needs time to settle on the carrier and find the bit clock before the frame sync: idle bits
// first (lyra's SIMPLEX_ACQUIRE_MS)
#define DSTAR_PREAMBLE_MS	120u

static radio_dstar_mem_t *mem;		// while running
static radio_dstar_stats_t stats;
static air_session_stats_t air_base;
static dstar_header_t header;		// the next transmission's (radio task)
static bool src_ok;			// MY is a callsign

void radio_dstar_init(const hal_audio_t *audio)
{
	mem = NULL;
	dstarVoiceInit(audio);
}

bool radio_dstar_fits(void)
{
	return board.air != NULL && (air_session_fit(board.air, &dstar_air_mode) & (AIR_FIT_RX | AIR_FIT_TX)) != 0;
}

bool radio_dstar_take(channel_t *ch)
{
	if (ch->kind != CODEPLUG_KIND_DSTAR || !radio_dstar_fits() || radio_listen_band(ch->rx_hz))
		return false;
	ch->mode = RADIO_MODE_DSTAR;
	ch->bw = RADIO_BW_12K5;
	return true;
}

// A callsign of letters and digits, at least one of each, up to eight; padded with spaces (lyra's callsign())
static bool callsign(uint8_t dst[8], const char *name)
{
	bool letter = false, digit = false;
	unsigned i = 0;

	memset(dst, ' ', 8);
	while (i < 8 && name[i] && name[i] != ' ') {
		unsigned ch = (unsigned char)name[i];

		if (ch >= 'a' && ch <= 'z')
			ch -= 'a' - 'A';
		if (ch >= 'A' && ch <= 'Z')
			letter = true;
		else if (ch >= '0' && ch <= '9')
			digit = true;
		else
			return false;
		dst[i++] = (uint8_t)ch;
	}
	return letter && digit && (name[i] == '\0' || name[i] == ' ');
}

// MY: the M17 callsign setting (one callsign for the digital voice modes that carry one), else the radio name
static bool my_call(uint8_t my[8])
{
	char name[CODEPLUG_NAME_LEN + 1];
	const settings_t *st = settings_begin();
	bool stored = (st->m17_can & SETTINGS_M17_STORED) != 0 && st->m17_src[0] != 0;

	if (stored) {
		memcpy(name, st->m17_src, sizeof st->m17_src < sizeof name ? sizeof st->m17_src : sizeof name - 1);
		name[sizeof st->m17_src < sizeof name ? sizeof st->m17_src : sizeof name - 1] = 0;
	}
	settings_end(hal_millis());	// nothing changed: nothing to save
	if (!stored)
		codeplug_radio_name(name);
	return callsign(my, name);
}

static void header_load(const channel_t *ch, uint16_t number)
{
	// No route (the VFO, or a channel's tag without one): CQCQCQ direct
	if (!dstar_channel_route(number, ch, &header)) {
		memset(&header, 0, sizeof header);
		memcpy(header.rpt1, "DIRECT  ", 8);
		memcpy(header.rpt2, "DIRECT  ", 8);
		memcpy(header.ur, "CQCQCQ  ", 8);
		memset(header.suffix, ' ', sizeof header.suffix);
	}
	src_ok = my_call(header.my);
}

static radio_dstar_mem_t *mem_get(void)
{
#if DSTAR_MEM_SHARED
	size_t len = 0;
	void *m = radio_p25_idle_mem(&len);

	if (m == NULL || len < sizeof(radio_dstar_mem_t) || ((uintptr_t)m & 7u) != 0)
		return NULL;
	return m;
#else
	return &own_mem;
#endif
}

bool radio_dstar_begin(const channel_t *ch, uint16_t number)
{
	radio_dstar_end();
	stats.begins++;
	header_load(ch, ch->kind == CODEPLUG_KIND_DSTAR ? number : 0);
	mem = mem_get();
	if (mem == NULL || !radio_dstar_fits()) {
		mem = NULL;
		stats.begin_fails++;
		return false;
	}
	dstarVoiceBegin(&mem->voice);
	if (!dstar_engine_open(&mem->eng, board.air, dstarVoiceHooks(), NULL)) {
		dstarVoiceEnd();
		mem = NULL;
		stats.begin_fails++;
		return false;
	}
	memset(&air_base, 0, sizeof air_base);
	return true;
}

void radio_dstar_end(void)
{
	if (mem == NULL)
		return;
	dstar_engine_close(&mem->eng);
	dstarVoiceEnd();
	mem = NULL;
}

bool radio_dstar_running(void)
{
	return mem != NULL;
}

void radio_dstar_retuned(void)
{
	if (mem != NULL)
		air_session_retuned(&mem->eng.session);
}

static void count(void)
{
	const air_session_stats_t *a = &mem->eng.session.stats;

	stats.rx_chunks += a->rx_chunks - air_base.rx_chunks;
	stats.tx_underruns += a->tx_underruns - air_base.tx_underruns;
	stats.tx_syms += a->tx_syms - air_base.tx_syms;
	air_base = *a;
}

bool radio_dstar_poll(radio_dstar_view_t *v)
{
	radio_dstar_view_t n = *v;
	bool changed;

	n.flags = 0;
	n.tx = AIR_TX_IDLE;
	if (mem != NULL) {
		dstar_voice_stats_t vs;

		dstarVoicePoll();
		count();
		n.flags = RADIO_DSTAR_ON;
		n.tx = (uint8_t)air_session_tx_state(&mem->eng.session);
		dstarVoiceGetStats(&vs);
		if (n.tx == AIR_TX_IDLE && dstarVoiceRx())
			n.flags |= RADIO_DSTAR_RX;
		if (n.tx == AIR_TX_IDLE && dstarVoicePlaying())
			n.flags |= RADIO_DSTAR_PLAYED;
		if (n.flags & RADIO_DSTAR_RX) {
			dstarVoiceHeard(n.src, NULL);
			if (vs.rx_calls != stats.rx_calls)
				stats.rx_calls = vs.rx_calls;
		}
		if (!src_ok)
			n.flags |= RADIO_DSTAR_NO_SRC;
	}
	n.fit = board.air != NULL ? (uint16_t)air_session_fit(board.air, &dstar_air_mode) : 0;
	{
		unsigned e = 8;

		while (e && header.ur[e - 1] == ' ')
			e--;
		memcpy(n.tx_ur, header.ur, e);
		n.tx_ur[e] = 0;
	}
	changed = memcmp(&n, v, sizeof n) != 0;
	*v = n;
	return changed;
}

static bool d_no_tx(void)
{
	return mem != NULL && (mem->eng.session.fit & AIR_FIT_TX) == 0;
}

static bool d_tx_prepare(void)
{
	if (mem == NULL)
		return false;
	src_ok = my_call(header.my);	// the setting may have changed since the channel started
	if (!src_ok)
		return false;
	char message[DSTAR_MESSAGE_CHARS + 1];
	unsigned len;

	dstar_message_read(message);
	for (len = 0; message[len]; len++) {
		if (message[len] < ' ' || message[len] > '~')
			message[len] = ' ';
	}
	while (len && message[len - 1] == ' ')
		len--;
	memset(mem->eng.tx_data.message, 0, sizeof mem->eng.tx_data.message);
	if (len) {
		memcpy(mem->eng.tx_data.message, message, len);
		memset(mem->eng.tx_data.message + len, ' ', DSTAR_MESSAGE_CHARS - len);
	}
	mem->eng.tx_data.dprs_len = 0;
	air_session_tx_preamble(&mem->eng.session, DSTAR_IDLE_DIBITS, DSTAR_PREAMBLE_MS);
	if (!dstar_engine_prime(&mem->eng, &header))
		return false;
	stats.tx_calls++;
	dstarVoiceTx(true);	// the encoder runs from the preamble on: the first frames are ready when asked
	return true;
}

static bool d_tx_go(void)
{
	return mem != NULL && air_session_tx_go(&mem->eng.session);
}

static void d_tx_stop(void)
{
	if (mem != NULL) {
		dstarVoiceTx(false);
		dstar_engine_stop(&mem->eng);
	}
}

static void d_tx_abort(void)
{
	if (mem != NULL) {
		dstarVoiceTx(false);
		air_session_tx_abort(&mem->eng.session);
	}
}

static uint8_t d_tx_state(void)
{
	return mem != NULL ? (uint8_t)air_session_tx_state(&mem->eng.session) : (uint8_t)AIR_TX_IDLE;
}

static void d_tx_clear(void)
{
	if (mem != NULL) {
		dstarVoiceTx(false);
		air_session_tx_clear(&mem->eng.session);
	}
}

const radio_air_ops_t radio_dstar_air = {
	radio_dstar_running, d_no_tx, d_tx_prepare, d_tx_go, d_tx_stop, d_tx_abort, d_tx_state, d_tx_clear,
};

void radio_dstar_stats(radio_dstar_stats_t *out)
{
	*out = stats;
}

#endif	// CONFIG_DSTAR
