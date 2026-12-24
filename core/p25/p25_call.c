// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// A conventional P25 voice call (p25.h): on receive, the units of p25_rx.c become a call with its fields and its
// voice frames in order; on transmit, the units are built and released symbol by symbol. Clause numbers are
// TIA-102.BAAA-A's.

#include "p25.h"
#if CONFIG_P25_AES
#include "p25_aes.h"
#endif
#if CONFIG_P25_TRUNK
#include "p25_tsbk.h"
#endif

#include <string.h>

// ── Receive ──
static void call_start(p25_call_rx_t *c, const p25_rx_unit_t *u, bool late)
{
	memset(&c->call, 0, sizeof c->call);
	c->call.nac = u->nac;
	c->call.late = late;
	c->call.algid = P25_ALGID_CLEAR;
	c->call.rssi_dbm = u->rssi_dbm;
	c->active = true;
	c->stats.calls++;
#if CONFIG_P25_AES
	c->mi_ok = c->sf_ok = c->ldu1_seen = false;
#endif
}

#if CONFIG_P25_AES
// Whether the call's key is held: algid and kid are the air's
static bool call_keyed(p25_call_rx_t *c)
{
	return c->aes && c->call.have_alg && c->call.algid == P25_ALGID_AES256 && p25_aes_use(c->aes, c->call.kid);
}

// A superframe's key stream starts: from the MI the header or the last encryption sync gave, else none
static void sf_start(p25_call_rx_t *c)
{
	c->sf_ok = c->mi_ok && call_keyed(c);
	if (c->sf_ok)
		p25_aes_start(c->aes, c->mi);
	if (c->mi_ok)
		c->mi = p25_mi_next(c->mi);	// the next one's, until its encryption sync says
}
#endif

static void call_end(p25_call_rx_t *c)
{
	if (!c->active)
		return;
	c->active = false;
	if (c->sink->end)
		c->sink->end(c->ctx);
}

static void on_unit(const p25_rx_unit_t *u, void *ctx)
{
	p25_call_rx_t *c = ctx;
	uint8_t buf[P25_HDR_BYTES];
	bool fresh = false, changed = false;
#if CONFIG_P25_AES
	uint64_t es_mi = 0;
	bool es_ok = false;
#endif

	c->stats.units++;
	if (p25_unit_sys_no_tx(u))
		c->stats.sys_no_tx++;
#if CONFIG_P25_TRUNK
	// A conventional channel on a blocked system's control channel (a trunked one's follower checks the status itself)
	if (!c->rx.trunk && p25_tsdu_sys_no_tx(u))
		c->stats.sys_no_tx++;
	if (c->sink->unit)
		c->sink->unit(u, c->ctx);
	// A stray header or late-entry voice unit on the control channel has no grant and may have no terminator.
	if (c->control_only)
		return;
#endif
	switch (u->duid) {
	case P25_DUID_HDU:
		// A header opens a call, also on top of one whose terminator was missed
		call_end(c);
		call_start(c, u, false);
		fresh = true;
		if (p25_hdu_get(u->air, buf) >= 0) {
			c->call.have_alg = true;
			c->call.algid = buf[10];
			c->call.kid = (uint16_t)(buf[11] << 8 | buf[12]);
#if CONFIG_P25_AES
			c->mi = p25_mi_get(buf);
			c->mi_ok = true;
#endif
			c->call.lc.mfid = buf[9];
			c->call.lc.tgid = (uint16_t)(buf[13] << 8 | buf[14]);
		}
		break;
	case P25_DUID_LDU1:
	case P25_DUID_LDU2:
		if (!c->active) {
			call_start(c, u, true);
			fresh = true;
		}
#if CONFIG_P25_AES
		// The LDU1 starts a superframe; an LDU2 whose LDU1 was lost starts it as that one would have
		if (u->duid == P25_DUID_LDU1 || !c->ldu1_seen)
			sf_start(c);
		c->ldu1_seen = u->duid == P25_DUID_LDU1;
#endif
		if (u->duid == P25_DUID_LDU1) {
			uint8_t raw[P25_LC_BYTES];
			p25_lc_t lc;

			if (p25_ldu_lc_get(u->air, raw) < 0) {
				c->stats.lc_fail++;
			} else if (p25_lc_parse(raw, &lc)) {
				if (!c->call.have_lc || memcmp(&lc, &c->call.lc, sizeof lc))
					changed = true;
				c->call.lc = lc;
				c->call.have_lc = true;
			}
		} else {
			uint8_t es[P25_ES_BYTES];

			if (p25_ldu_es_get(u->air, es) < 0) {
				c->stats.es_fail++;
			} else {
				uint16_t kid = (uint16_t)(es[10] << 8 | es[11]);

				if (!c->call.have_alg || es[9] != c->call.algid || kid != c->call.kid)
					changed = true;
				c->call.have_alg = true;
				c->call.algid = es[9];
				c->call.kid = kid;
#if CONFIG_P25_AES
				es_mi = p25_mi_get(es);
				es_ok = true;
#endif
			}
		}
		break;
	case P25_DUID_TDU:
	case P25_DUID_TDULC:
		call_end(c);
		return;
	default:
		return;
	}
#if CONFIG_P25_AES
	{
		bool k = c->call.algid != P25_ALGID_CLEAR && call_keyed(c);

		if (k != c->call.decrypted)
			changed = true;
		c->call.decrypted = k;
	}
#endif
	if (u->rssi_dbm)
		c->call.rssi_dbm = u->rssi_dbm;
	if (fresh) {
		if (c->sink->start)
			c->sink->start(&c->call, c->ctx);
	} else if (changed && c->sink->update) {
		c->sink->update(&c->call, c->ctx);
	}
	if (u->duid == P25_DUID_HDU)
		return;
	// Encrypted voice decodes to noise: it stays here, but with its key held and its superframe's message indicator
	// known. (A late entry learns the algorithm with its first LDU2; an LDU1 before that is taken as clear, as a call
	// without encryption sync is)
	bool dec = false;
#if CONFIG_P25_AES
	dec = c->call.algid != P25_ALGID_CLEAR && c->sf_ok;
	// The encryption sync's MI, for the next superframe: after this LDU2's voice took its key stream
	if (es_ok && c->call.algid != P25_ALGID_CLEAR) {
		c->mi = es_mi;
		c->mi_ok = true;
	}
#endif
	if (c->call.algid != P25_ALGID_CLEAR && !dec)
		return;
	for (uint8_t n = 0; n < P25_VOICE_FRAMES; n++) {
		uint8_t imbe[P25_IMBE_BYTES];
		int errs = p25_ldu_voice_get(u->air, n, imbe);

#if CONFIG_P25_AES
		if (dec)
			p25_aes_apply(c->aes, p25_aes_ldu_offset(u->duid == P25_DUID_LDU2, n), imbe, P25_IMBE_BYTES);
#endif
		c->stats.voice++;
		c->stats.voice_bits += (uint32_t)P25_VOICE_ERRS_TOTAL(errs);
		if (P25_VOICE_ERRS_BAD(errs))
			c->stats.voice_bad++;
		if (c->sink->voice)
			c->sink->voice(imbe, (uint8_t)errs, c->ctx);
	}
}

static void on_lost(void *ctx)
{
	call_end(ctx);
}

void p25_call_rx_init(p25_call_rx_t *c, uint16_t nac, const p25_call_sink_t *sink, void *ctx)
{
	memset(c, 0, sizeof *c);
	c->sink = sink;
	c->ctx = ctx;
	// (on_unit's context is c; the framer's is c->rx, the same address)
	p25_rx_init(&c->rx, nac, on_unit, on_lost, c);
}

// ── Transmit ──
enum { TX_HDU, TX_LDU1, TX_LDU2, TX_TERM, TX_DONE };

#if CONFIG_P25_AES_TX
// The encryption octets of a header or an encryption sync: ALGID and key ID at alg, the MI at the start
static void tx_crypt_put(const p25_call_tx_t *t, uint8_t *b, uint8_t alg)
{
	b[alg] = P25_ALGID_CLEAR;
	if (t->aes) {
		p25_mi_put(b, t->mi);
		b[alg] = P25_ALGID_AES256;
		b[alg + 1] = (uint8_t)(t->kid >> 8);
		b[alg + 2] = (uint8_t)t->kid;
	}
}
#else
#define tx_crypt_put(t, b, alg)	((b)[alg] = P25_ALGID_CLEAR)
#endif

static void tx_unit(p25_call_tx_t *t, uint8_t state)
{
	t->state = state;
	t->sent = 0;
	t->nvoice = 0;
	if (state == TX_HDU) {
		uint8_t hdr[P25_HDR_BYTES] = { 0 };	// clear voice: no message indicator

		tx_crypt_put(t, hdr, 10);
		hdr[13] = (uint8_t)(t->tgid >> 8);
		hdr[14] = (uint8_t)t->tgid;
		t->nsyms = t->ready = P25_HDU_SYMS;
		p25_unit_begin(t->unit, t->nsyms, t->nac, P25_DUID_HDU, t->ss);
		p25_hdu_put(t->unit, hdr);
	} else if (state == TX_LDU1 || state == TX_LDU2) {
#if CONFIG_P25_AES_TX
		uint8_t lsd[2] = { 0, 0 };	// none to send
#else
		static const uint8_t lsd[2] = { 0, 0 };
#endif

		// Nothing of an LDU goes out before its first voice frame: an end that comes first sends the terminator
		// right after the LDU before (8.2.2), not an LDU of silence
		t->nsyms = P25_LDU_SYMS;
		t->ready = 0;
		p25_unit_begin(t->unit, t->nsyms, t->nac, state == TX_LDU1 ? P25_DUID_LDU1 : P25_DUID_LDU2, t->ss);
#if CONFIG_P25_AES_TX
		// An LDU1 starts a superframe's key stream, the LDU2 after it goes on with it and carries the next one's
		// MI. Low speed data is encrypted as the voice is
		if (t->aes) {
			if (state == TX_LDU1)
				p25_aes_start(t->aes, t->mi);
			else
				t->mi = p25_mi_next(t->mi);
			p25_aes_apply(t->aes, p25_aes_lsd_offset(state == TX_LDU2), lsd, sizeof lsd);
		}
#endif
		if (state == TX_LDU1) {
			p25_ldu_lc_put(t->unit, t->lc);
		} else {
			uint8_t es[P25_ES_BYTES] = { 0 };

			tx_crypt_put(t, es, 9);
			p25_ldu_es_put(t->unit, es);
		}
		p25_ldu_lsd_put(t->unit, lsd);
	} else if (state == TX_TERM) {
		t->nsyms = t->ready = P25_TDU_SYMS;
		p25_unit_begin(t->unit, t->nsyms, t->nac, P25_DUID_TDU, t->ss);
	} else {
		t->nsyms = t->ready = 0;
	}
}

void p25_call_tx_begin(p25_call_tx_t *t, uint16_t nac, const p25_lc_t *lc, uint8_t ss)
{
	memset(t, 0, sizeof *t);
	t->nac = nac;
	t->ss = ss;
	t->tgid = lc->lcf == P25_LCF_GROUP ? lc->tgid : 0;
	p25_lc_build(lc, t->lc);
	tx_unit(t, TX_HDU);
}

#if CONFIG_P25_AES_TX
void p25_call_tx_aes(p25_call_tx_t *t, struct p25_aes *a, uint16_t kid, uint64_t mi)
{
	t->aes = a;
	t->kid = kid;
	t->mi = mi;
	tx_unit(t, TX_HDU);	// the header again, now with them
}
#endif

uint16_t p25_call_tx_ready(const p25_call_tx_t *t, uint16_t *first)
{
	*first = t->sent;
	return (uint16_t)(t->ready - t->sent);
}

void p25_call_tx_sent(p25_call_tx_t *t, uint16_t n)
{
	t->sent = (uint16_t)(t->sent + n);
	if (t->sent < t->nsyms || t->state == TX_DONE)
		return;
	switch (t->state) {
	case TX_HDU:
		tx_unit(t, t->ending ? TX_TERM : TX_LDU1);
		break;
	case TX_LDU1:
		// A terminator may follow either LDU (8.2.2)
		tx_unit(t, t->ending ? TX_TERM : TX_LDU2);
		break;
	case TX_LDU2:
		tx_unit(t, t->ending ? TX_TERM : TX_LDU1);
		break;
	default:
		tx_unit(t, TX_DONE);
		break;
	}
}

bool p25_call_tx_wants_voice(const p25_call_tx_t *t)
{
	return (t->state == TX_LDU1 || t->state == TX_LDU2) && t->nvoice < P25_VOICE_FRAMES;
}

void p25_call_tx_voice(p25_call_tx_t *t, const uint8_t imbe[P25_IMBE_BYTES])
{
	if (!p25_call_tx_wants_voice(t))
		return;
#if CONFIG_P25_AES_TX
	uint8_t enc[P25_IMBE_BYTES];

	if (t->aes) {
		memcpy(enc, imbe, sizeof enc);
		p25_aes_apply(t->aes, p25_aes_ldu_offset(t->state == TX_LDU2, t->nvoice), enc, sizeof enc);
		imbe = enc;
	}
#endif
	p25_ldu_voice_put(t->unit, t->nvoice, imbe);
	t->nvoice++;
	t->ready = p25_ldu_voice_sym(t->nvoice);
}

void p25_call_tx_end(p25_call_tx_t *t, const uint8_t silence[P25_IMBE_BYTES])
{
	t->ending = true;
	// An LDU without a voice frame yet has nothing of it on air: not sent at all
	if ((t->state == TX_LDU1 || t->state == TX_LDU2) && t->nvoice == 0) {
		tx_unit(t, TX_TERM);
		return;
	}
	while (p25_call_tx_wants_voice(t))
		p25_call_tx_voice(t, silence);
}

bool p25_call_tx_done(const p25_call_tx_t *t)
{
	return t->state == TX_DONE;
}

#if CONFIG_P25_TRUNK
void p25_call_tx_single(p25_call_tx_t *t, uint16_t nsyms)
{
	// As a terminator: the unit goes out whole, then the transmission is done
	t->state = TX_TERM;
	t->ending = true;
	t->nvoice = 0;
	t->nsyms = t->ready = nsyms;
	t->sent = 0;
}
#endif
