// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// YSF on the VFO or a channel, the radio core's side (radio_ysf.h). The engine, the frames and the codeplug block are
// lyra's (core/ysf, her radio_ysf.c, which this follows for the parameters and the station ID); the voice path is
// the DMR vocoder's as NXDN's (radio_nxdn.c), P25's for VW, and the memory is P25's idle block.
#include "config.h"
#if CONFIG_YSF	// the whole file
#include <stddef.h>
#include <string.h>
#include "board.h"
#include "hal_time.h"
#include "radio/radio_ysf.h"
#include "radio/radio_callsign.h"
#include "radio/radio_bands.h"
#include "ysf/ysf_codeplug.h"
#include "codeplug/codeplug_modes.h"
#include "dmr/ambe/ambeVoice.h"
#include "dmr/call/dmr_call.h"
#include "radio/radio_air_mem.h"	// the memory it runs in, taking turns with the other air modes

static radio_ysf_mem_t *mem;		// while running
static ysf_engine_t *eng;		// &mem->eng while running
static bool src_ok;			// the source callsign is set

// The voice path a call or a transmission goes through
enum { VOICE_NONE, VOICE_AMBE, VOICE_VW };
static volatile uint8_t rx_kind;	// the call in hand plays through this one (provider task)
static bool rx_open;			// ... and it was told of the call (provider task)

void radio_ysf_init(void)
{
	mem = NULL;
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
// (docs/spec/ysf-codeplug.md 2), else DN to ALL, DG-ID 0, wide. Data FR, and VW in a build
// without the full-rate vocoder, aren't sent: DN instead
static void params(const channel_t *ch, uint16_t number, ysf_engine_cfg_t *c)
{
	ysf_conv_cfg_t cc;

	memset(c, 0, sizeof *c);
	c->silence = dmr_ambe_silence;
#if RADIO_YSF_VW
	c->silence_vw = imbe_silence;
#endif
	c->cm = YSF_CM_GROUP;
	c->mr = YSF_MR_DIRECT;
	c->dt = YSF_DT_VD_MODE2;
	if (number != 0 && ch->kind == CODEPLUG_KIND_YSF && ysf_conv_load(number, ch, &cc)) {
		if (cc.conv.dt == YSF_DT_VD_MODE1 || (RADIO_YSF_VW && cc.conv.dt == YSF_DT_VOICE_FR))
			c->dt = cc.conv.dt;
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

// ── Voice: the DMR side's voice path (ambeVoice.h), its sink on receive and its source on transmit, or for VW P25's
// (p25Voice.h). The hooks run in the provider's task, the only one feeding either while YSF runs (the DMR stack and P25
// are stopped). A Data FR call has no voice: it isn't played.
//
// Each path has a PCM stream of its own and the board plays one, so they take turns. The radio task alone starts and
// stops them: a call asks for its path (path_want), the next tick changes over (path_set), and until then the call's
// voice is dropped: a tick, while the header before the first voice frame lasts 100 ms. A hook touches only the path in
// force (path), so nothing feeds one that is stopping ──
#if RADIO_YSF_VW
static volatile uint8_t path, path_want;

// When YSF was last heard or sent on this channel (radio task). A hotspot stays on YSF for some seconds after (10 by
// default); a VW over later than VW_HELD_MS goes out with the lead that catches one scanning its modes
#define VW_HELD_MS	5000u
static uint32_t held_ms;
static bool held;

static void vw_lead(void)
{
	eng->cfg.vw_lead = held && hal_millis() - held_ms < VW_HELD_MS ? 0 : YSF_LEAD_HEADERS;
}

// Radio task
static void path_set(uint8_t to)
{
	path_want = to;
	if (path == to)
		return;
	path = VOICE_NONE;
	if (to == VOICE_VW) {
		ambeVoiceStop();
	} else {
		// Stopped and begun again: nothing of the call it played is left for the next one
		p25VoiceEnd();
		p25VoiceBegin(&mem->vw);
		ambeVoiceStart();
	}
	path = to;
}

static void path_begin(uint8_t dt)
{
	held = false;
	p25VoiceBegin(&mem->vw);	// its stream starts with the first call or PTT
	path = path_want = dt == YSF_DT_VOICE_FR ? VOICE_VW : VOICE_AMBE;
	if (path == VOICE_AMBE)
		ambeVoiceStart();
}

static void path_end(void)
{
	path = path_want = VOICE_NONE;
	ambeVoiceStop();
	p25VoiceEnd();
}

// Every tick: the path the call in hand asked for, not under a transmission (that has its own)
static void path_tick(void)
{
	bool sending = ysf_engine_tx_state(eng) != AIR_TX_IDLE;

	if (!sending)
		path_set(path_want);
	if (sending || eng->view.rx_active) {
		held = true;
		held_ms = hal_millis();
	}
	if (path == VOICE_VW)
		p25VoicePoll();
}

#define PATH_IS(k)	(path == (k))
#define PATH_WANT(k)	(path_want = (k))
#else
// The half-rate path alone
static void path_begin(uint8_t dt)
{
	(void)dt;
	ambeVoiceStart();
}

static void path_end(void)
{
	ambeVoiceStop();
}

static void path_tick(void)
{
}

#define PATH_IS(k)	((k) == VOICE_AMBE)
#define PATH_WANT(k)	((void)0)
#endif

static uint8_t voice_kind(uint8_t dt)
{
	if (dt == YSF_DT_VD_MODE1 || dt == YSF_DT_VD_MODE2)
		return VOICE_AMBE;
	return RADIO_YSF_VW && dt == YSF_DT_VOICE_FR ? VOICE_VW : VOICE_NONE;
}

// The call in hand goes to path k: that path is in force, and has been told of the call
static bool rx_ready(uint8_t k)
{
	if (rx_kind != k)
		return false;
	if (!PATH_IS(k)) {
		PATH_WANT(k);	// again: a transmission in between took the other path
		return false;
	}
	if (!rx_open) {
		rx_open = true;
#if RADIO_YSF_VW
		if (k == VOICE_VW) {
			p25VoiceHooks()->rx_start(NULL, NULL);
			return true;
		}
#endif
		const dmr_voice_sink_t *s = ambeVoiceSink();

		s->begin(NULL, s->ctx);
	}
	return true;
}

static void v_start(const ysf_call_t *call, void *ctx)
{
	uint8_t k = voice_kind(call->fich.dt);

	(void)ctx;
	rx_open = false;
	rx_kind = k;
	if (k != VOICE_NONE)
		(void)rx_ready(k);
}

static void v_voice(const uint8_t vch[9], void *ctx)
{
	const dmr_voice_sink_t *s = ambeVoiceSink();

	(void)ctx;
	if (rx_ready(VOICE_AMBE))
		s->frame(vch, s->ctx);
}

static void v_end(void *ctx)
{
	(void)ctx;
	if (rx_open) {
#if RADIO_YSF_VW
		if (rx_kind == VOICE_VW) {
			p25VoiceHooks()->rx_end(NULL);
		} else
#endif
		{
			const dmr_voice_sink_t *s = ambeVoiceSink();

			s->end(s->ctx);
		}
	}
	rx_open = false;
	rx_kind = VOICE_NONE;
}

#if RADIO_YSF_VW
static void v_vw(const uint8_t imbe[FEC_IMBE88_BYTES], uint8_t errs, void *ctx)
{
	(void)ctx;
	if (rx_ready(VOICE_VW))
		p25VoiceHooks()->rx_voice(imbe, errs, NULL);
}

static bool v_vw_tx(uint8_t imbe[FEC_IMBE88_BYTES], void *ctx)
{
	(void)ctx;
	return PATH_IS(VOICE_VW) && p25VoiceHooks()->tx_voice(imbe, NULL);
}
#endif

static bool v_tx(uint8_t vch[9], void *ctx)
{
	const dmr_voice_source_t *s = ambeVoiceSource();

	(void)ctx;
	return s->next(vch, s->ctx);
}

// ── WIRES-X (lyra's radio_ysf.c): a command goes out as one Data FR burst; the node answers in Data FR, assembled
// here in the provider's task and taken by the radio task's tick ──
static void wx_frame(const ysf_rx_frame_t *f, void *ctx)
{
	uint8_t expected = mem->wx.expected;

	(void)ctx;
	if (expected == 0 || mem->wx.ready)
		return;
	// A node answers on any DG-ID: a channel listening to DG-ID 0 takes them all, one with its own DG-ID that one
	// or the DG-ID it sends on (a split channel)
	if (f != NULL && eng->cfg.rx_dgid != 0 && f->fich.sc != eng->cfg.rx_dgid && f->fich.sc != eng->cfg.tx_dgid)
		return;
	if (ysf_wx_rx_frame(&mem->wx.rx, f)) {
		__atomic_thread_fence(__ATOMIC_RELEASE);
		mem->wx.ready = true;
	}
}

bool radio_ysf_wx_stage(uint8_t command, uint32_t room, uint32_t now_ms)
{
	if (eng == NULL || mem->wx.view.state == RADIO_WX_WAITING ||
	    (eng->session.fit & (AIR_FIT_RX | AIR_FIT_TX)) != (AIR_FIT_RX | AIR_FIT_TX))
		return false;
	ysf_identity_t id;
	ysf_identity_load(&id);
	src_ok = callsigns(&id, &eng->cfg);
	if (!src_ok || !ysf_wx_request(command, room, &mem->wx.sequence, mem->wx.unit))
		return false;
	mem->wx.sequence++;
	mem->wx.command = command;
	mem->wx.view.command = command;
	mem->wx.room = room;
	mem->wx.started_ms = now_ms;
	mem->wx.view.state = RADIO_WX_WAITING;
	if (command == YSF_WX_ALL) {
		mem->wx.view.list_count = 0;	// the rows go first: a reader takes count before a row
		mem->wx.view.list_partial = false;
		mem->wx.view.list_start = (uint16_t)room;
	}
	mem->wx.staged = true;
	// Half duplex: anything assembled before this command is not its reply (expected is 0: the provider is out)
	ysf_wx_rx_reset(&mem->wx.rx);
	mem->wx.ready = false;
	return true;
}

bool radio_ysf_wx_transmitting(void)
{
	return eng != NULL && mem->wx.transmitting;
}

void radio_ysf_wx_refused(void)
{
	if (eng == NULL)
		return;
	mem->wx.staged = false;
	mem->wx.view.state = RADIO_WX_REFUSED;
	mem->wx.expected = 0;
}

static void wx_show_reply(const ysf_wx_reply_t *r)
{
	static const uint8_t states[] = {
		[YSF_WX_OFFLINE] = RADIO_WX_OFFLINE, [YSF_WX_BUSY] = RADIO_WX_BUSY,
		[YSF_WX_UNLINKED] = RADIO_WX_UNLINKED, [YSF_WX_LINKED] = RADIO_WX_LINKED,
	};

	memcpy(mem->wx.view.node, r->node, sizeof mem->wx.view.node);
	memcpy(mem->wx.view.name, r->name, sizeof mem->wx.view.name);
	mem->wx.view.node_id = r->node_id;
	mem->wx.view.room = r->room;
	mem->wx.view.state = states[r->status];
	mem->wx.expected = 0;
}

// The reply in hand against the command sent: true when it settles the command
static bool wx_take(uint8_t command)
{
	uint8_t kind = ysf_wx_rx_kind(&mem->wx.rx);

	if (command == YSF_WX_ALL) {
		if (kind != YSF_WX_ALL || !ysf_wx_parse_list(&mem->wx.rx, &mem->wx.list))
			return false;
		mem->wx.view.list_total = mem->wx.list.total;
		mem->wx.view.list_partial = mem->wx.list.partial;
		__atomic_thread_fence(__ATOMIC_RELEASE);
		mem->wx.view.list_count = mem->wx.list.count;
		mem->wx.view.state = RADIO_WX_LISTED;
		mem->wx.expected = 0;
		return true;
	}
	ysf_wx_reply_t *r = &mem->wx.reply;
	if ((kind != YSF_WX_DX && kind != YSF_WX_LINK) || !ysf_wx_parse_reply(&mem->wx.rx, r))
		return false;
	if (command == YSF_WX_DX) {
		if (kind != YSF_WX_DX)
			return false;
		wx_show_reply(r);
		return true;
	}
	// A connect or disconnect: the node may answer with its DX status instead of the ACK (lyra's
	// wiresx-status-confirmation). Only a status that agrees with the command settles it; a link answered with
	// another room, or an unlink with "linked", is the node's old state: wait on
	if (r->status == YSF_WX_LINKED && (command == YSF_WX_UNLINK || mem->wx.room != r->room))
		return false;
	if (command == YSF_WX_UNLINK && kind == YSF_WX_DX && r->status != YSF_WX_UNLINKED)
		return false;
	wx_show_reply(r);
	return true;
}

void radio_ysf_wx_tick(uint32_t now_ms)
{
	if (eng == NULL || mem->wx.view.state != RADIO_WX_WAITING)
		return;
	if (mem->wx.staged || mem->wx.transmitting) {
		// The node's time runs from the end of the burst: a long lead takes nothing off it
		mem->wx.started_ms = now_ms;
		return;
	}
	if (mem->wx.ready) {
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
		if (!wx_take(mem->wx.expected)) {
			// Not the reply awaited, or broken: listen for the next one
			ysf_wx_rx_reset(&mem->wx.rx);
		}
		__atomic_thread_fence(__ATOMIC_RELEASE);
		mem->wx.ready = false;
	}
	uint32_t wait = mem->wx.command == YSF_WX_ALL ? 12000u : 6000u;
	if (mem->wx.view.state == RADIO_WX_WAITING && now_ms - mem->wx.started_ms >= wait) {
		mem->wx.view.state = RADIO_WX_TIMEOUT;
		mem->wx.expected = 0;
	}
}

static volatile uint32_t wx_reads;

uint32_t radio_ysf_wx_reads(void)
{
	return wx_reads;
}

void radio_ysf_wx_snapshot(radio_ysf_wx_view_t *out)
{
	wx_reads = wx_reads + 1;	// the UI task only: one writer
	memset(out, 0, sizeof *out);
	if (eng == NULL)
		return;
	*out = mem->wx.view;
	out->node[sizeof out->node - 1] = 0;
	out->name[sizeof out->name - 1] = 0;
}

bool radio_ysf_wx_room(uint8_t i, ysf_wx_room_t *out)
{
	if (eng == NULL || i >= mem->wx.view.list_count || i >= YSF_WX_PAGE)
		return false;
	__atomic_thread_fence(__ATOMIC_ACQUIRE);
	*out = mem->wx.list.room[i];
	out->name[sizeof out->name - 1] = 0;
	return true;
}

static const ysf_engine_hooks_t voice_hooks = {
	.rx_fr = wx_frame,
	.rx_start = v_start, .rx_voice = v_voice, .rx_end = v_end, .tx_voice = v_tx,
#if RADIO_YSF_VW
	.rx_vw = v_vw, .tx_vw = v_vw_tx,
#endif
};

// The encoder runs from the header on, so the first voice frames are ready when the engine asks
static void voice_tx(bool on)
{
#if RADIO_YSF_VW
	if (on)
		path_set(voice_kind(eng->cfg.dt));
	if (path == VOICE_VW) {
		p25VoiceTx(on);
		return;
	}
#endif
	const dmr_voice_source_t *s = ambeVoiceSource();

	if (on)
		s->begin(s->ctx);
	else
		s->end(s->ctx);
}

static radio_ysf_mem_t *mem_get(void)
{
	size_t len = 0;
	void *m = radio_air_idle_mem(&len);

	if (m == NULL || len < sizeof(radio_ysf_mem_t) || ((uintptr_t)m & 7u) != 0)
		return NULL;
	return m;
}

bool radio_ysf_begin(const channel_t *ch, uint16_t number)
{
	ysf_engine_cfg_t cfg;

	radio_ysf_end();
	params(ch, number, &cfg);
	mem = mem_get();
	if (mem == NULL || fit(cfg.narrow) == 0) {
		mem = NULL;
		return false;
	}
	eng = &mem->eng;
	memset(&mem->wx, 0, sizeof mem->wx);
	rx_kind = VOICE_NONE;
	rx_open = false;
	path_begin(cfg.dt);	// before the engine: its first call may come at once
	if (!ysf_engine_begin(eng, board.air, &cfg, &voice_hooks, NULL)) {
		path_end();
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
	v_end(NULL);
	path_end();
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
		path_tick();
		ysf_engine_view(eng, &ev);
		n.flags = RADIO_YSF_ON;
		if (ev.rx_active) {
			n.flags |= RADIO_YSF_RX;
			if (ev.rx_played && rx_kind != VOICE_NONE)
				n.flags |= RADIO_YSF_PLAYED;
			n.dgid = ev.rx.fich.sc;
			memcpy(n.src, ev.rx.src, sizeof n.src);
			n.src[sizeof n.src - 1] = 0;
		}
		if (eng->cfg.narrow)
			n.flags |= RADIO_YSF_NARROW;
		n.wx_state = mem->wx.view.state;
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
		n.wx_state = RADIO_WX_IDLE;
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
	if (mem->wx.staged) {
		// A WIRES-X command: data only, no voice (stage checked the callsign), after lyra's 200 ms lead
		air_session_tx_preamble(&eng->session, 0x77, 200);
		mem->wx.transmitting = ysf_engine_tx_prepare_data(eng, mem->wx.unit);
		return mem->wx.transmitting;
	}
	if (ysf_engine_tx_state(eng) == AIR_TX_IDLE) {
		ysf_identity_t id;

		// The callsign setting may have changed since the channel started (the identity record is radio-wide)
		ysf_identity_load(&id);
		src_ok = callsigns(&id, &eng->cfg);
		if (!src_ok)
			return false;
#if RADIO_YSF_VW
		vw_lead();
#endif
	}
	air_session_tx_preamble(&eng->session, 0x77, 200);	// ysf.md: the receiver's lead before the header
	if (!ysf_engine_tx_prepare(eng))
		return false;
	voice_tx(true);
	return true;
}

static bool ysf_tx_go(void)
{
	if (eng == NULL || !ysf_engine_tx_go(eng))
		return false;
	if (mem->wx.transmitting) {
		mem->wx.staged = false;
		mem->wx.expected = mem->wx.command;	// the node's reply is listened for from now
	}
	return true;
}

static void ysf_tx_stop(void)
{
	if (eng != NULL && !mem->wx.transmitting) {
		voice_tx(false);	// the engine fills the frame on air with silence
		ysf_engine_tx_stop(eng);
	}
}

static void ysf_tx_abort(void)
{
	if (eng != NULL) {
		if (mem->wx.staged || mem->wx.transmitting)
			radio_ysf_wx_refused();
		mem->wx.transmitting = false;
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
		mem->wx.transmitting = false;
	}
}

const radio_air_ops_t radio_ysf_air = {
	radio_ysf_running, ysf_no_tx, ysf_tx_prepare, ysf_tx_go, ysf_tx_stop, ysf_tx_abort, ysf_tx_state, ysf_tx_clear,
};

#endif	// CONFIG_YSF
