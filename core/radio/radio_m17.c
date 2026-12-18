// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 M17Forge contributors
// M17 on a channel, the radio core's side (radio_m17.h)
#include "config.h"
#if CONFIG_M17	// the whole file
#include <stddef.h>
#include <string.h>
#include "board.h"
#include "radio/radio_m17.h"
#include "settings/settings.h"
#include "hal_time.h"
#include "m17/m17_codeplug.h"
#include "radio/radio_bands.h"
#include "codeplug/codeplug_modes.h"
#if CONFIG_P25
#include "radio/radio_p25.h"
#define M17_MEM_SHARED	1	// P25's memory is idle while M17 runs, and made large enough for it (radio_p25.c)
#else
#define M17_MEM_SHARED	0
static radio_m17_mem_t own_mem;
#endif

static radio_m17_settings_t set;
static volatile uint8_t set_seq, set_taken;	// a change from another task, taken by the radio task's poll
static radio_m17_mem_t *mem;		// while running
static radio_m17_stats_t stats;
static air_session_stats_t air_base;
static m17_engine_view_t ev_base;
// A stored M17 channel's own CAN and destination (its tag, m17_codeplug.h), over the settings' while it runs
static bool chan_on;
static m17_conv_t chan;

// The stored settings (settings_t m17_*), or the defaults: broadcast, CAN 0, every call heard
static void load(void)
{
	const settings_t *st = settings_begin();

	memset(&set, 0, sizeof set);
	set.rx_can = M17_CAN_ANY;
	if (st->m17_can & SETTINGS_M17_STORED) {
		memcpy(set.src, st->m17_src, RADIO_M17_CS_LEN);
		memcpy(set.dst, st->m17_dst, RADIO_M17_CS_LEN);
		set.tx_can = st->m17_can & 15u;
		if (st->m17_rx_can)
			set.rx_can = (uint8_t)((st->m17_rx_can - 1u) & 15u);
	}
	settings_end(hal_millis());	// nothing changed: nothing to save
	if (!set.dst[0])
		strcpy(set.dst, "@ALL");
}

static void store(void)
{
	settings_t *st = settings_begin();

	memset(st->m17_src, 0, sizeof st->m17_src);
	memset(st->m17_dst, 0, sizeof st->m17_dst);
	memcpy(st->m17_src, set.src, strlen(set.src));
	if (strcmp(set.dst, "@ALL"))
		memcpy(st->m17_dst, set.dst, strlen(set.dst));
	st->m17_can = (uint8_t)((st->m17_can & SETTINGS_DSTAR_FLAT) | SETTINGS_M17_STORED | set.tx_can);
	st->m17_rx_can = set.rx_can == M17_CAN_ANY ? 0 : (uint8_t)(set.rx_can + 1u);
	settings_end(hal_millis());
}

void radio_m17_init(const hal_audio_t *audio)
{
	load();
	mem = NULL;
	m17VoiceInit(audio);
}

void radio_m17_settings(radio_m17_settings_t *out)
{
	*out = set;
}

void radio_m17_set_settings(const radio_m17_settings_t *s)
{
	set = *s;
	set.src[RADIO_M17_CS_LEN] = set.dst[RADIO_M17_CS_LEN] = 0;
	set.tx_can &= 15u;
	if (set.rx_can != M17_CAN_ANY)
		set.rx_can &= 15u;
	if (!set.dst[0])
		strcpy(set.dst, "@ALL");
	set_seq++;
	store();
}

bool radio_m17_fits(void)
{
	return board.air != NULL && (m17_engine_fit(board.air) & (AIR_FIT_RX | AIR_FIT_TX)) != 0;
}

bool radio_m17_take(channel_t *ch)
{
	if (ch->kind != CODEPLUG_KIND_M17 || !radio_m17_fits() || radio_listen_band(ch->rx_hz))
		return false;
	ch->mode = RADIO_MODE_M17;
	ch->bw = RADIO_BW_12K5;
	return true;
}

// Where PTT goes: a stored channel's destination, else the settings'
static const char *tx_dst(void)
{
	return chan_on ? chan.dest : set.dst;
}

static void params(m17_engine_cfg_t *c)
{
	char name[CODEPLUG_NAME_LEN + 1];
	const char *src = set.src;

	memset(c, 0, sizeof *c);
	if (!src[0]) {
		size_t n;

		codeplug_radio_name(name);
		n = strlen(name);
		while (n && name[n - 1] == ' ')
			name[--n] = 0;
		src = name;
	}
	c->tx_inhibit = !m17_callsign_encode(src, c->src);
	if (!m17_callsign_encode(tx_dst(), c->dst))
		m17_callsign_encode("@ALL", c->dst);
	c->tx_can = set.tx_can;
	c->rx_can = set.rx_can;
	// A stored channel sends its own CAN; it hears every CAN when the settings' CAN RX is Any, else its own only
	if (chan_on) {
		c->tx_can = chan.can;
		if (set.rx_can != M17_CAN_ANY)
			c->rx_can = chan.can;
	}
}

__attribute__((weak)) void radio_m17_lend(m17_voice_region_t out[M17_VOICE_REGIONS])
{
	memset(out, 0, M17_VOICE_REGIONS * sizeof(*out));
}

__attribute__((weak)) void radio_m17_unlend(void)
{
}

static radio_m17_mem_t *mem_get(void)
{
#if M17_MEM_SHARED
	size_t len = 0;
	void *m = radio_p25_idle_mem(&len);

	if (m == NULL || len < sizeof(radio_m17_mem_t) || ((uintptr_t)m & 7u) != 0)
		return NULL;
	return m;
#else
	return &own_mem;
#endif
}

bool radio_m17_begin(const channel_t *ch, uint16_t number)
{
	m17_engine_cfg_t cfg;
	m17_voice_region_t lent[M17_VOICE_REGIONS];

	radio_m17_end();
	chan_on = m17_conv_load(number, ch, &chan);
	stats.begins++;
	set_taken = set_seq;
	params(&cfg);
	mem = mem_get();
	if (mem == NULL || board.air == NULL || m17_engine_fit(board.air) == 0) {
		mem = NULL;
		stats.begin_fails++;
		return false;
	}
	radio_m17_lend(lent);
	if (!m17VoiceBegin(&mem->voice, lent)) {
		radio_m17_unlend();
		mem = NULL;
		stats.begin_fails++;
		return false;
	}
	if (!m17_engine_begin(&mem->eng, board.air, &cfg, m17VoiceHooks(), NULL)) {
		m17VoiceEnd();
		radio_m17_unlend();
		mem = NULL;
		stats.begin_fails++;
		return false;
	}
	memset(&air_base, 0, sizeof air_base);
	memset(&ev_base, 0, sizeof ev_base);
	return true;
}

void radio_m17_end(void)
{
	if (mem == NULL)
		return;
	m17_engine_end(&mem->eng);
	m17VoiceEnd();
	radio_m17_unlend();
	mem = NULL;
}

bool radio_m17_running(void)
{
	return mem != NULL;
}

bool radio_m17_no_call(void)
{
	return mem != NULL && mem->eng.cfg.tx_inhibit;
}

void radio_m17_retuned(void)
{
	if (mem != NULL)
		m17_engine_retuned(&mem->eng);
}

#define ADD(f) (stats.f += ev->f - ev_base.f)
static void count(const m17_engine_view_t *ev)
{
	const air_session_stats_t *a = &mem->eng.session.stats;

	ADD(rx_calls);
	ADD(tx_calls);
	ADD(tx_filler);
	ADD(frames);
	ADD(lsf_bad);
	ADD(lich_bad);
	ADD(fec_bits);
	ADD(voice);
	ADD(can_rejects);
	ev_base = *ev;
	stats.rx_chunks += a->rx_chunks - air_base.rx_chunks;
	stats.tx_underruns += a->tx_underruns - air_base.tx_underruns;
	stats.tx_syms += a->tx_syms - air_base.tx_syms;
	air_base = *a;
}
#undef ADD

bool radio_m17_poll(radio_m17_view_t *v)
{
	radio_m17_view_t n;
	m17_engine_view_t ev;
	bool changed;

	if (mem == NULL) {
		n = *v;
		n.flags = 0;
		n.tx = AIR_TX_IDLE;
	} else {
		m17VoicePoll();
		if (set_taken != set_seq && m17_engine_tx_state(&mem->eng) == AIR_TX_IDLE) {
			m17_engine_cfg_t cfg;

			set_taken = set_seq;
			params(&cfg);
			m17_engine_set(&mem->eng, &cfg);
		}
		m17_engine_view(&mem->eng, &ev);
		count(&ev);
		n = *v;
		n.flags = RADIO_M17_ON;
		if (ev.rx_active) {
			n.flags |= RADIO_M17_RX;
			if (ev.rx_played)
				n.flags |= RADIO_M17_PLAYED;
			if (ev.rx_late)
				n.flags |= RADIO_M17_LATE;
		}
		if (mem->eng.cfg.tx_inhibit)
			n.flags |= RADIO_M17_NO_SRC;
		n.tx = ev.tx;
		if (ev.rx_have_lsf) {
			uint16_t t = (uint16_t)(ev.rx_lsf[M17_LSF_TYPE] << 8 | ev.rx_lsf[M17_LSF_TYPE + 1]);

			m17_callsign_decode(ev.rx_lsf + M17_LSF_SRC, n.src);
			m17_callsign_decode(ev.rx_lsf + M17_LSF_DST, n.dst);
			n.can = (uint8_t)M17_TYPE_CAN(t);
		}
	}
	n.fit = board.air != NULL ? (uint16_t)m17_engine_fit(board.air) : 0;
	memcpy(n.tx_dst, tx_dst(), sizeof n.tx_dst);
	changed = memcmp(&n, v, sizeof n) != 0;
	*v = n;
	return changed;
}

static bool m17_no_tx(void)
{
	return mem != NULL && (mem->eng.session.fit & AIR_FIT_TX) == 0;
}

static bool m17_tx_prepare(void)
{
	if (mem == NULL || !m17_engine_tx_prepare(&mem->eng))
		return false;
	m17VoiceTx(true);	// the encoder runs from the preamble on: the first frames are ready when asked
	return true;
}

static bool m17_tx_go(void)
{
	return mem != NULL && m17_engine_tx_go(&mem->eng);
}

static void m17_tx_stop(void)
{
	if (mem != NULL) {
		m17VoiceTx(false);
		m17_engine_tx_stop(&mem->eng);
	}
}

static void m17_tx_abort(void)
{
	if (mem != NULL) {
		m17VoiceTx(false);
		m17_engine_tx_abort(&mem->eng);
	}
}

static uint8_t m17_tx_state(void)
{
	return mem != NULL ? (uint8_t)m17_engine_tx_state(&mem->eng) : (uint8_t)AIR_TX_IDLE;
}

static void m17_tx_clear(void)
{
	if (mem != NULL) {
		m17VoiceTx(false);
		m17_engine_tx_clear(&mem->eng);
	}
}

const radio_air_ops_t radio_m17_air = {
	radio_m17_running, m17_no_tx, m17_tx_prepare, m17_tx_go, m17_tx_stop, m17_tx_abort, m17_tx_state, m17_tx_clear,
};

void radio_m17_stats(radio_m17_stats_t *out)
{
	*out = stats;
}

void radio_m17_reset_stats(void)
{
	memset(&stats, 0, sizeof stats);
}

#endif	// CONFIG_M17
