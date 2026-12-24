// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// NXDN conventional voice on a channel (nxdn_engine.h).
#include "nxdn_engine.h"
#include "config.h"

#include <string.h>

const air_mode_t *nxdn_engine_mode(bool rate9600)
{
	return rate9600 ? &nxdn_air_mode_9600 : &nxdn_air_mode;
}

uint32_t nxdn_engine_fit(const hal_air_t *air, bool rate9600)
{
	return air_session_fit(air, nxdn_engine_mode(rate9600));
}

#if CONFIG_DPMR
uint32_t nxdn_engine_fit_dpmr(const hal_air_t *air)
{
	return air_session_fit(air, &dpmr_air_mode);
}

static bool is_dpmr(const nxdn_engine_t *e) { return e->cfg.dpmr; }
static const nxdn_call_t *rx_call(const nxdn_engine_t *e) { return e->cfg.dpmr ? &e->drx.call : &e->rx.call; }
#else
static bool is_dpmr(const nxdn_engine_t *e) { (void)e; return false; }
static const nxdn_call_t *rx_call(const nxdn_engine_t *e) { return &e->rx.call; }
#endif

// ── Receive (provider's task) ──
static void view_begin(nxdn_engine_t *e) { e->seq++; }
static void view_end(nxdn_engine_t *e) { e->seq++; }

// The squelch on top of the RAN (TS 1-B 4.1.7): every call, or only the ones to our group, to all or to us. Nothing
// is played before the VCALL is in (the call layer holds the voice too)
static bool wanted(const nxdn_engine_t *e, const nxdn_call_t *c)
{
	if (!c->have_vcall)
		return false;
	if (!e->cfg.rx_gid)
		return true;
	if (c->vcall.call_type == NXDN_CALL_INDIVIDUAL)
		return c->vcall.dst == e->cfg.unit_id;
	return c->vcall.dst == e->cfg.rx_gid || c->vcall.dst == NXDN_ID_ALL;
}

static uint16_t key_for(const nxdn_engine_t *e, uint8_t cipher, uint8_t id)
{
#if CONFIG_NXDN_SCRAMBLER
	if (cipher == NXDN_CIPHER_SCRAMBLE && id < NXDN_KEY_IDS && e->hooks.traffic_key) {
		uint16_t key = e->hooks.traffic_key(e->cfg.system, cipher, id, e->ctx);
		if (key <= NXDN_SCRAMBLE_KEY_MAX)
			return key;
	}
#else
	(void)e;
	(void)cipher;
	(void)id;
#endif
	return 0;
}

#if CONFIG_NXDN_AES
static bool aes_load(nxdn_engine_t *e, uint8_t id, aes256_ctx_t *to)
{
	uint8_t key[AES256_KEY_BYTES];
	bool have = id < NXDN_KEY_IDS && e->hooks.aes_key && e->hooks.aes_key(e->cfg.system, id, key, e->ctx);

	if (have)
		aes256Init(to, key);
	nxdn_aes_wipe(key, sizeof key);
	return have;
}
#endif

static void rx_fields(nxdn_engine_t *e, const nxdn_call_t *c, bool start)
{
	bool play;

	if (is_dpmr(e)) {
		// dPMR: every call on the channel (no squelch by ID yet), an encrypted one with its key
		play = !c->iv && c->vcall.cipher == NXDN_CIPHER_NONE;
#if CONFIG_DPMR_AES
		if (c->vcall.cipher == NXDN_CIPHER_AES) {
			if (start || e->view.rx.vcall.cipher != NXDN_CIPHER_AES || c->vcall.key_id != e->view.rx.vcall.key_id)
				e->drx.aes_have_key = aes_load(e, c->vcall.key_id, &e->drx.aes_key);
			play = c->aes_ready;
		}
#endif
	} else {
		if (start || c->vcall.cipher != e->view.rx.vcall.cipher || c->vcall.key_id != e->view.rx.vcall.key_id) {
			e->rx.scramble_key = key_for(e, c->vcall.cipher, c->vcall.key_id);
#if CONFIG_NXDN_AES
			if (c->vcall.cipher == NXDN_CIPHER_AES)
				e->rx.aes_have_key = aes_load(e, c->vcall.key_id, &e->rx.aes_key);
#endif
		}
		play = wanted(e, c) && !c->iv && (c->vcall.cipher == NXDN_CIPHER_NONE || e->rx.scramble_key);
#if CONFIG_NXDN_AES
		if (c->vcall.cipher == NXDN_CIPHER_AES)
			play = wanted(e, c) && c->aes_ready;
#endif
	}

	view_begin(e);
	e->view.rx = *c;
	e->view.rx_active = true;
	e->view.rx_played = play;
	if (start)
		e->view.rx_calls++;
	view_end(e);
	if (play && !e->played) {
		e->played = true;
		if (e->hooks.rx_start)
			e->hooks.rx_start(c, e->ctx);
	} else if (play) {
		if (e->hooks.rx_update)
			e->hooks.rx_update(c, e->ctx);
	} else if (e->played) {
		// A field that came in late says the call is not for us after all (or it turned encrypted)
		e->played = false;
		if (e->hooks.rx_end)
			e->hooks.rx_end(e->ctx);
	}
}

static void on_start(const nxdn_call_t *c, void *ctx)
{
	nxdn_engine_t *e = ctx;

	e->played = false;
	rx_fields(e, c, true);
}

static void on_update(const nxdn_call_t *c, void *ctx)
{
	rx_fields(ctx, c, false);
}

static void on_voice(const uint8_t ehr[NXDN_EHR_BYTES], void *ctx)
{
	nxdn_engine_t *e = ctx;

	// The squelch settings changed inside this call: it is judged again with the fields it has
	if (e->recheck) {
		e->recheck = false;
		rx_fields(e, rx_call(e), false);
	}
	if (e->played && e->hooks.rx_voice)
		e->hooks.rx_voice(ehr, e->ctx);
}

static void on_end(void *ctx)
{
	nxdn_engine_t *e = ctx;

	view_begin(e);
	e->view.rx_active = false;
	e->view.rx_played = false;
	view_end(e);
	if (e->played && e->hooks.rx_end)
		e->hooks.rx_end(e->ctx);
	e->played = false;
}

static const nxdn_call_sink_t sink = { on_start, on_update, on_voice, on_end };

// ── Transmit ──
#if CONFIG_DPMR
// dPMR: the same loop on the dPMR call (dpmr_frame.h); the vocoder's 72-bit frames are its TCH as they are
static void dpmr_fill(nxdn_engine_t *e, uint16_t lead)
{
	for (;;) {
		uint16_t first, n = dpmr_tx_ready(&e->dtx, &first), space;

		if (dpmr_tx_done(&e->dtx)) {
			air_session_tx_finish(&e->session);
			return;
		}
		if (e->tx_stop && !e->tx_ended) {
			e->tx_ended = true;
			dpmr_tx_end(&e->dtx, e->cfg.silence);
			continue;
		}
		if (!n) {
			uint8_t tch[DPMR_TCH_BYTES];

			if (e->hooks.tx_voice && e->hooks.tx_voice(tch, e->ctx) && dpmr_tx_voice(&e->dtx, tch))
				continue;
			if (!e->hooks.tx_voice ||
			    (air_session_tx_state(&e->session) != AIR_TX_PRIMING && air_session_tx_queued(&e->session) < lead)) {
				if (e->hooks.tx_voice)
					e->view.tx_filler++;
				if (!dpmr_tx_voice(&e->dtx, e->cfg.silence))
					return;
			} else {
				return;
			}
			continue;
		}
		space = air_session_tx_space(&e->session);
		if (!space)
			return;
		if (n > space)
			n = space;
		if (!air_session_tx(&e->session, dpmr_tx_syms(&e->dtx), first, n))
			return;
		dpmr_tx_sent(&e->dtx, n);
	}
}
#endif

// Symbols to the session while its queue has room. A voice frame the encoder has not made yet is waited for as
// long as the air can spare: once less than the provider's lead plus one more chunk is queued, silence goes instead
static void tx_fill(void *ctx)
{
	nxdn_engine_t *e = ctx;
	const hal_air_t *air = e->session.air;
	uint16_t lead = (uint16_t)(((uint32_t)air->tx_lead_ms * e->mode->profile.sym_rate) / 1000 + air->tx_chunk_syms);

#if CONFIG_DPMR
	if (e->cfg.dpmr) {
		dpmr_fill(e, lead);
		return;
	}
#endif
	for (;;) {
		uint16_t first, n = nxdn_call_tx_ready(&e->tx, &first), space;

		if (nxdn_call_tx_done(&e->tx)) {
			air_session_tx_finish(&e->session);
			return;
		}
		if (e->tx_stop && !e->tx_ended) {
			e->tx_ended = true;
			nxdn_call_tx_end(&e->tx, e->cfg.silence);
			continue;
		}
		if (!n) {
			uint8_t ehr[NXDN_EHR_BYTES];

			// (not done and nothing ready: a frame waits for its next voice frame)
			if (e->hooks.tx_voice && e->hooks.tx_voice(ehr, e->ctx) && nxdn_call_tx_voice(&e->tx, ehr))
				continue;
			if (!e->hooks.tx_voice ||
				   (air_session_tx_state(&e->session) != AIR_TX_PRIMING && air_session_tx_queued(&e->session) < lead)) {
				// (before the transmitter is on nothing is lost by waiting: the preamble and header are queued)
				if (e->hooks.tx_voice)
					e->view.tx_filler++;
				if (!nxdn_call_tx_voice(&e->tx, e->cfg.silence))
					return;
			} else {
				return;
			}
			continue;
		}
		space = air_session_tx_space(&e->session);
		if (!space)
			return;
		if (n > space)
			n = space;
		if (!air_session_tx(&e->session, nxdn_call_tx_syms(&e->tx), first, n))
			return;
		nxdn_call_tx_sent(&e->tx, n);
	}
}

static const air_session_ops_t ops = { .tx_fill = tx_fill };

bool nxdn_engine_begin(nxdn_engine_t *e, const hal_air_t *air, const nxdn_engine_cfg_t *cfg,
		       const nxdn_engine_hooks_t *hooks, void *ctx)
{
	memset(e, 0, sizeof *e);
	e->cfg = *cfg;
	e->hooks = *hooks;
	e->ctx = ctx;
#if CONFIG_DPMR
	if (cfg->dpmr) {
		e->mode = &dpmr_air_mode;
		dpmr_call_rx_init(&e->drx, &sink, e);
		// The frame buffer holds one dPMR frame: a superframe's unit of two comes in two pieces (dpmr.h)
		_Static_assert(NXDN_FRAME_SYMS == DPMR_FRAME_SYMS, "one frame buffer");
		return air_session_open(&e->session, air, e->mode, &e->drx, e->frame, e->soft, NXDN_FRAME_SYMS, &ops, e);
	}
#endif
	e->mode = nxdn_engine_mode(cfg->rate9600);
	nxdn_call_rx_init(&e->rx, cfg->rx_ran, &sink, e);
	return air_session_open(&e->session, air, e->mode, &e->rx.rx, e->frame, e->soft, NXDN_FRAME_SYMS, &ops, e);
}

void nxdn_engine_end(nxdn_engine_t *e)
{
	air_session_close(&e->session);
#if CONFIG_NXDN_AES
	if (!is_dpmr(e))
		nxdn_call_rx_clear_aes(&e->rx);
#endif
#if CONFIG_DPMR_AES
	if (is_dpmr(e))
		dpmr_call_rx_clear_aes(&e->drx);
#endif
#if CONFIG_NXDN_AES_TX
	nxdn_aes_wipe(&e->tx, sizeof e->tx);
	nxdn_engine_tx_key(e, NULL);
#endif
}

#if CONFIG_NXDN_AES_TX
void nxdn_engine_tx_key(nxdn_engine_t *e, const uint8_t key[AES256_KEY_BYTES])
{
	e->tx_have_key = key != NULL;
	if (key != NULL)
		aes256Init(&e->tx_aes_key, key);
	else
		nxdn_aes_wipe(&e->tx_aes_key, sizeof e->tx_aes_key);
}
#endif

void nxdn_engine_retuned(nxdn_engine_t *e)
{
	air_session_retuned(&e->session);
}

void nxdn_engine_set(nxdn_engine_t *e, const nxdn_engine_cfg_t *cfg)
{
	bool rate = e->cfg.rate9600, dpmr = is_dpmr(e);

	e->cfg = *cfg;
	e->cfg.rate9600 = rate;		// the mode is the session's: a new rate is a new session
#if CONFIG_DPMR
	e->cfg.dpmr = dpmr;		// ... and so is dPMR
#endif
	if (!dpmr) {
		e->rx.rx.ran = cfg->rx_ran;
		e->rx.scramble_key = key_for(e, e->rx.call.vcall.cipher, e->rx.call.vcall.key_id);
	}
	e->recheck = true;
}

bool nxdn_engine_tx_prepare(nxdn_engine_t *e)
{
	const nxdn_engine_cfg_t *cfg = &e->cfg;
	uint8_t cipher = cfg->tx_cipher;
	uint8_t id = cfg->tx_key_id;

	if (cfg->tx_inhibit)
		return false;
	uint16_t key = key_for(e, cipher, id);
	bool aes = false;
#if CONFIG_NXDN_AES_TX
	aes = cipher == NXDN_CIPHER_AES && id < NXDN_KEY_IDS && e->tx_have_key && !is_dpmr(e);
#if CONFIG_DPMR_AES
	if (cipher == NXDN_CIPHER_AES && id < NXDN_KEY_IDS && e->tx_have_key && is_dpmr(e))
		aes = true;
	else
#endif
	if (aes && !e->tx_seed && air_session_tx_state(&e->session) == AIR_TX_IDLE)
		return false;
#endif
	if (cipher != NXDN_CIPHER_NONE && !aes && (!key || is_dpmr(e)))
		return false;	// (dPMR has no scrambler here: never its voice in the clear instead)
	if (!air_session_is_open(&e->session) || !(e->session.fit & AIR_FIT_TX) || !e->cfg.silence)
		return false;
#if CONFIG_DPMR
	if (e->cfg.dpmr) {
		// Mode 1 (clause 10.1.2): the header, voice superframes, the End frame. No own ID: receive only
		if (!e->cfg.dpmr_tx.calling)
			return false;
		if (air_session_tx_state(&e->session) == AIR_TX_IDLE) {
			e->tx_stop = e->tx_ended = false;
#if CONFIG_DPMR_AES
			if (aes) {
				dmrAesSeq_t *seq = e->tx_seq;

				e->tx_seq = NULL;
				if (!dpmr_tx_begin_aes(&e->dtx, &e->cfg.dpmr_tx, &e->tx_aes_key, id, seq, e->cfg.silence))
					return false;
			} else
#endif
				dpmr_tx_begin(&e->dtx, &e->cfg.dpmr_tx);
		}
		return air_session_tx_prime(&e->session);
	}
#endif
	if (air_session_tx_state(&e->session) == AIR_TX_IDLE) {
		nxdn_vcall_t v = {
			.msg = NXDN_MSG_VCALL,
			.cc_opt = e->cfg.emergency ? NXDN_CC_EMERGENCY : 0,
			.call_type = e->cfg.tx_call_type,
			.voice_opt = e->cfg.rate9600 ? NXDN_VOICE_9600_EHR : NXDN_VOICE_4800_EHR,
			.src = e->cfg.unit_id,
			.dst = e->cfg.tx_dst,
			.cipher = cipher,
			.key_id = cipher == NXDN_CIPHER_NONE ? 0 : id,
		};

		e->tx_stop = e->tx_ended = false;
		// A subscriber unit sends inbound, direct or through a repeater (table 5.2-2)
#if CONFIG_NXDN_AES_TX
		if (aes) {
			uint64_t seed = e->tx_seed;

			e->tx_seed = 0;
			if (!nxdn_call_tx_begin_aes(&e->tx, &v, e->cfg.tx_ran, NXDN_DIR_INBOUND, e->cfg.rate9600,
						    &e->tx_aes_key, seed))
				return false;
		} else
#endif
		{
			nxdn_call_tx_begin(&e->tx, &v, e->cfg.tx_ran, NXDN_DIR_INBOUND, e->cfg.rate9600);
			e->tx.scramble_key = key;
		}
	}
	return air_session_tx_prime(&e->session);
}

bool nxdn_engine_tx_go(nxdn_engine_t *e)
{
	if (!air_session_tx_go(&e->session))
		return false;
	e->view.tx_calls++;
	return true;
}

void nxdn_engine_tx_stop(nxdn_engine_t *e)
{
	e->tx_stop = true;
}

void nxdn_engine_tx_abort(nxdn_engine_t *e)
{
	air_session_tx_abort(&e->session);
}

air_tx_state_t nxdn_engine_tx_state(const nxdn_engine_t *e)
{
	return air_session_tx_state(&e->session);
}

void nxdn_engine_tx_clear(nxdn_engine_t *e)
{
	air_session_tx_clear(&e->session);
}

void nxdn_engine_view(const nxdn_engine_t *e, nxdn_engine_view_t *out)
{
	uint8_t seq;

	// The provider's task writes the view in a few instructions: read again if it did meanwhile
	do {
		seq = e->seq;
		*out = e->view;
	} while ((seq & 1) || seq != e->seq);
	out->tx = (uint8_t)air_session_tx_state(&e->session);
}
