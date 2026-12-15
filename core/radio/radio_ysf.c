// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// YSF on the VFO or a channel, the radio core's side (radio_ysf.h). The engine, the frames and the codeplug block are
// lyra's (core/ysf, her radio_ysf.c, which this follows for the parameters and the station ID); the voice path is
// the DMR vocoder's as NXDN's (radio_nxdn.c), and the memory is P25's idle block.
#include "config.h"
#if CONFIG_YSF	// the whole file
#include <stddef.h>
#include <string.h>
#include "board.h"
#include "radio/radio_ysf.h"
#include "radio/radio_callsign.h"
#include "radio/radio_bands.h"
#include "ysf/ysf_codeplug.h"
#include "codeplug/codeplug_modes.h"
#include "dmr/ambe/ambeVoice.h"
#include "dmr/call/dmr_call.h"
#if CONFIG_P25 && !defined(HAL_VOCODER_LEND_BYTES)
#include "radio/radio_p25.h"
#define YSF_MEM_SHARED	1	// P25's memory is idle while YSF runs, and made large enough for it (radio_p25.c)
#else
#define YSF_MEM_SHARED	0
static ysf_engine_t own_mem;
#endif

static ysf_engine_t *eng;		// while running
static bool src_ok;			// the source callsign is set
static volatile bool rx_ambe;		// the call in hand plays through the vocoder (provider task)

void radio_ysf_init(void)
{
	eng = NULL;
}

static uint32_t fit(bool narrow)
{
	return board.air != NULL ? ysf_engine_fit(board.air, narrow) : 0;
}

bool radio_ysf_fits(void)
{
	return ((fit(false) | fit(true)) & (AIR_FIT_RX | AIR_FIT_TX)) != 0;
}

bool radio_ysf_take(channel_t *ch)
{
	if (ch->kind != CODEPLUG_KIND_YSF || !radio_ysf_fits() || radio_listen_band(ch->rx_hz))
		return false;
	ch->mode = RADIO_MODE_YSF;
	ch->bw = RADIO_BW_12K5;
	return true;
}

// CSD3 Rem4 names the transmitting equipment: five characters from the chip's unique ID, else from the callsign
// (lyra's source_radio_id)
static void station_id(const char src[YSF_CALLSIGN_LEN], char id[YSF_CALLSIGN_LEN])
{
	static const char alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
	hal_chip_t chip;
	const uint8_t *bytes = (const uint8_t *)src;
	unsigned n = YSF_CALLSIGN_LEN;
	uint32_t hash = 2166136261u;

	if (board.system != NULL && board.system->chip != NULL && board.system->chip(&chip) &&
	    (chip.uid[0] | chip.uid[1] | chip.uid[2])) {
		bytes = (const uint8_t *)chip.uid;
		n = sizeof chip.uid;
	}
	for (unsigned i = 0; i < n; i++)
		hash = (hash ^ bytes[i]) * 16777619u;
	memset(id, ' ', YSF_CALLSIGN_LEN);
	for (unsigned i = 0; i < 5; i++, hash >>= 5)
		id[i] = alphabet[hash & 31u];
}

// The source callsign: the codeplug's YSF identity record when it names one, else the digital modes' setting or the
// radio name. False: none
static bool callsigns(const ysf_identity_t *id, ysf_engine_cfg_t *c)
{
	char name[CODEPLUG_NAME_LEN + 1];

	if (id->src[0]) {
		strncpy(name, id->src, sizeof name - 1);
		name[sizeof name - 1] = 0;
	} else {
		radio_callsign(name);
	}
	name[YSF_CALLSIGN_LEN] = 0;
	ysf_callsign_pack(name, (uint8_t *)c->src);
	ysf_callsign_pack(id->down, (uint8_t *)c->down);
	ysf_callsign_pack(id->up, (uint8_t *)c->up);
	memset(c->rem1, ' ', YSF_CALLSIGN_LEN);
	memset(c->rem2, ' ', YSF_CALLSIGN_LEN);
	memset(c->rem3, ' ', YSF_CALLSIGN_LEN);
	station_id(c->src, c->rem4);
	for (unsigned i = 0; i < YSF_CALLSIGN_LEN; i++) {
		if (c->src[i] != ' ')
			return true;
	}
	return false;
}

// The engine's configuration for channel ch at number (0: the VFO). A live YSF channel's tag gives it
// (docs/spec/ysf-codeplug.md 2), else DN to ALL, DG-ID 0, wide. VW and Data FR aren't sent: DN instead
static void params(const channel_t *ch, uint16_t number, ysf_engine_cfg_t *c)
{
	ysf_conv_cfg_t cc;

	memset(c, 0, sizeof *c);
	c->silence = dmr_ambe_silence;
	c->cm = YSF_CM_GROUP;
	c->mr = YSF_MR_DIRECT;
	c->dt = YSF_DT_VD_MODE2;
	if (number != 0 && ch->kind == CODEPLUG_KIND_YSF && ysf_conv_load(number, ch, &cc)) {
		if (cc.conv.dt == YSF_DT_VD_MODE1)
			c->dt = YSF_DT_VD_MODE1;
		c->narrow = cc.conv.narrow;
		c->rx_dgid = cc.conv.rx_dgid;
		c->tx_dgid = cc.conv.tx_dgid;
		ysf_callsign_pack(cc.conv.dest, (uint8_t *)c->dest);
	} else {
		ysf_callsign_pack(YSF_CP_DEST_ALL, (uint8_t *)c->dest);
		ysf_identity_load(&cc.id);
	}
	src_ok = callsigns(&cc.id, c);
}

// ── Voice: the DMR side's voice path (ambeVoice.h), its sink on receive and its source on transmit. The hooks run in
// the provider's task, the only one feeding that path while YSF runs (the DMR stack is stopped); the audio stream is
// started and stopped by the radio task (begin, end). A VW or Data FR call has no AMBE voice: it isn't played ──
static void v_start(const ysf_call_t *call, void *ctx)
{
	const dmr_voice_sink_t *s = ambeVoiceSink();

	(void)ctx;
	rx_ambe = call->fich.dt == YSF_DT_VD_MODE1 || call->fich.dt == YSF_DT_VD_MODE2;
	if (rx_ambe)
		s->begin(NULL, s->ctx);
}

static void v_voice(const uint8_t vch[9], void *ctx)
{
	const dmr_voice_sink_t *s = ambeVoiceSink();

	(void)ctx;
	if (rx_ambe)
		s->frame(vch, s->ctx);
}

static void v_end(void *ctx)
{
	const dmr_voice_sink_t *s = ambeVoiceSink();

	(void)ctx;
	if (rx_ambe)
		s->end(s->ctx);
	rx_ambe = false;
}

static bool v_tx(uint8_t vch[9], void *ctx)
{
	const dmr_voice_source_t *s = ambeVoiceSource();

	(void)ctx;
	return s->next(vch, s->ctx);
}

static const ysf_engine_hooks_t voice_hooks = {
	.rx_start = v_start, .rx_voice = v_voice, .rx_end = v_end, .tx_voice = v_tx,
};

// The encoder runs from the header on, so the first voice frames are ready when the engine asks
static void voice_tx(bool on)
{
	const dmr_voice_source_t *s = ambeVoiceSource();

	if (on)
		s->begin(s->ctx);
	else
		s->end(s->ctx);
}

static ysf_engine_t *mem_get(void)
{
#if YSF_MEM_SHARED
	size_t len = 0;
	void *m = radio_p25_idle_mem(&len);

	if (m == NULL || len < sizeof(ysf_engine_t) || ((uintptr_t)m & 7u) != 0)
		return NULL;
	return m;
#else
	return &own_mem;
#endif
}

bool radio_ysf_begin(const channel_t *ch, uint16_t number)
{
	ysf_engine_cfg_t cfg;

	radio_ysf_end();
	params(ch, number, &cfg);
	eng = mem_get();
	if (eng == NULL || fit(cfg.narrow) == 0) {
		eng = NULL;
		return false;
	}
	rx_ambe = false;
	ambeVoiceStart();	// before the engine: its first call may come at once
	if (!ysf_engine_begin(eng, board.air, &cfg, &voice_hooks, NULL)) {
		ambeVoiceStop();
		eng = NULL;
		return false;
	}
	return true;
}

void radio_ysf_end(void)
{
	if (eng == NULL)
		return;
	ysf_engine_end(eng);	// the provider closed: no hook runs after this
	if (rx_ambe) {
		const dmr_voice_sink_t *s = ambeVoiceSink();

		s->end(s->ctx);
		rx_ambe = false;
	}
	ambeVoiceStop();
	eng = NULL;
}

bool radio_ysf_running(void)
{
	return eng != NULL;
}

bool radio_ysf_no_call(void)
{
	return eng != NULL && !src_ok;
}

void radio_ysf_retuned(void)
{
	if (eng != NULL)
		ysf_engine_retuned(eng);
}

bool radio_ysf_poll(radio_ysf_view_t *v)
{
	radio_ysf_view_t n = *v;	// the last call heard stays
	ysf_engine_view_t ev;

	n.flags = 0;
	n.tx = AIR_TX_IDLE;
	if (eng != NULL) {
		ysf_engine_view(eng, &ev);
		n.flags = RADIO_YSF_ON;
		if (ev.rx_active) {
			n.flags |= RADIO_YSF_RX;
			if (ev.rx_played && rx_ambe)
				n.flags |= RADIO_YSF_PLAYED;
			n.dgid = ev.rx.fich.sc;
			memcpy(n.src, ev.rx.src, sizeof n.src);
			n.src[sizeof n.src - 1] = 0;
		}
		if (eng->cfg.narrow)
			n.flags |= RADIO_YSF_NARROW;
		if (!src_ok)
			n.flags |= RADIO_YSF_NO_SRC;
		n.tx = ev.tx;
		n.tx_dgid = eng->cfg.tx_dgid;
		n.fit = (uint16_t)fit(eng->cfg.narrow);
		ysf_callsign_unpack((const uint8_t *)eng->cfg.dest, n.talk);
		if (!n.talk[0])
			strcpy(n.talk, YSF_CP_DEST_ALL);
	} else {
		n.fit = (uint16_t)fit(false);
	}
	bool changed = memcmp(&n, v, sizeof n) != 0;
	*v = n;
	return changed;
}

static bool ysf_no_tx(void)
{
	return eng != NULL && (eng->session.fit & AIR_FIT_TX) == 0;
}

static bool ysf_tx_prepare(void)
{
	if (eng == NULL)
		return false;
	if (ysf_engine_tx_state(eng) == AIR_TX_IDLE) {
		ysf_identity_t id;

		// The callsign setting may have changed since the channel started (the identity record is radio-wide)
		ysf_identity_load(&id);
		src_ok = callsigns(&id, &eng->cfg);
		if (!src_ok)
			return false;
	}
	if (!ysf_engine_tx_prepare(eng))
		return false;
	voice_tx(true);
	return true;
}

static bool ysf_tx_go(void)
{
	return eng != NULL && ysf_engine_tx_go(eng);
}

static void ysf_tx_stop(void)
{
	if (eng != NULL) {
		voice_tx(false);	// the engine fills the frame on air with silence
		ysf_engine_tx_stop(eng);
	}
}

static void ysf_tx_abort(void)
{
	if (eng != NULL) {
		voice_tx(false);
		ysf_engine_tx_abort(eng);
	}
}

static uint8_t ysf_tx_state(void)
{
	return eng != NULL ? (uint8_t)ysf_engine_tx_state(eng) : (uint8_t)AIR_TX_IDLE;
}

static void ysf_tx_clear(void)
{
	if (eng != NULL) {
		voice_tx(false);
		ysf_engine_tx_clear(eng);
	}
}

const radio_air_ops_t radio_ysf_air = {
	radio_ysf_running, ysf_no_tx, ysf_tx_prepare, ysf_tx_go, ysf_tx_stop, ysf_tx_abort, ysf_tx_state, ysf_tx_clear,
};

#endif	// CONFIG_YSF
