// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// dPMR Mode 1 transmit framing and the matching field decoders (dpmr_frame.h). ETSI TS 102 658 V2.6.1: clause 5
// (frames), 6.1 (syncs, channel codes, preamble), 7 (CRC, Hamming (12,8), PN9 scrambling, interleaving), 11.1
// (voice superframe) and annex A.1.2 (B2 address mapping).
#include "dpmr_frame.h"

#include <string.h>

static const uint8_t FS1[6] = { 0x57, 0xFF, 0x5F, 0x75, 0xD5, 0x77 };
static const uint8_t FS2[3] = { 0x5F, 0xF7, 0x7D };
static const uint8_t FS3[3] = { 0x7D, 0xDF, 0xF5 };
// Table 6.1
static const uint8_t CC_TABLE[64][3] = {
	{0x57,0x5F,0x77},{0x57,0x75,0x77},{0x57,0xDD,0x75},{0x57,0xF7,0x75},{0x55,0x57,0x7D},{0x55,0x7D,0x7D},
	{0x55,0xD5,0x7F},{0x55,0xFF,0x7F},{0x5F,0x55,0x5F},{0x5F,0x7F,0x5F},{0x5F,0xD7,0x5D},{0x5F,0xFD,0x5D},
	{0x5D,0x5D,0x55},{0x5D,0x77,0x55},{0x5D,0xDF,0x57},{0x5D,0xF5,0x57},{0x77,0x5D,0xD7},{0x77,0x77,0xD7},
	{0x77,0xDF,0xD5},{0x77,0xF5,0xD5},{0x75,0x55,0xDD},{0x75,0x7F,0xDD},{0x75,0xD7,0xDF},{0x75,0xFD,0xDF},
	{0x7F,0x57,0xFF},{0x7F,0x7D,0xFF},{0x7F,0xD5,0xFD},{0x7F,0xFF,0xFD},{0x7D,0x5F,0xF5},{0x7D,0x75,0xF5},
	{0x7D,0xDD,0xF7},{0x7D,0xF7,0xF7},{0xD7,0x55,0xF7},{0xD7,0x7F,0xF7},{0xD7,0xD7,0xF5},{0xD7,0xFD,0xF5},
	{0xD5,0x5D,0xFD},{0xD5,0x77,0xFD},{0xD5,0xDF,0xFF},{0xD5,0xF5,0xFF},{0xDF,0x5F,0xDF},{0xDF,0x75,0xDF},
	{0xDF,0xDD,0xDD},{0xDF,0xF7,0xDD},{0xDD,0x57,0xD5},{0xDD,0x7D,0xD5},{0xDD,0xD5,0xD7},{0xDD,0xFF,0xD7},
	{0xF7,0x57,0x57},{0xF7,0x7D,0x57},{0xF7,0xD5,0x55},{0xF7,0xFF,0x55},{0xF5,0x5F,0x5D},{0xF5,0x75,0x5D},
	{0xF5,0xDD,0x5F},{0xF5,0xF7,0x5F},{0xFF,0x5D,0x7F},{0xFF,0x77,0x7F},{0xFF,0xDF,0x7D},{0xFF,0xF5,0x7D},
	{0xFD,0x55,0x75},{0xFD,0x7F,0x75},{0xFD,0xD7,0x77},{0xFD,0xFD,0x77},
};
// Table 7.2: the parity nibble each data bit (X7 first) adds; the syndrome of a single error in bit j of a word
static const uint8_t HAM_COL[12] = { 14, 7, 10, 5, 11, 12, 6, 3, 8, 4, 2, 1 };

// ── Bit buffers, MSB first ──
static unsigned get_bit(const uint8_t *b, unsigned i) { return (b[i >> 3] >> (7 - (i & 7))) & 1u; }
static void put_bit(uint8_t *b, unsigned i, unsigned v)
{
	uint8_t m = (uint8_t)(0x80u >> (i & 7));
	b[i >> 3] = v ? (uint8_t)(b[i >> 3] | m) : (uint8_t)(b[i >> 3] & ~m);
}
static void put_bits(uint8_t *b, unsigned *pos, uint32_t v, unsigned n)
{
	while (n--)
		put_bit(b, (*pos)++, (v >> n) & 1u);
}
static uint32_t get_bits(const uint8_t *b, unsigned pos, unsigned n)
{
	uint32_t v = 0;
	while (n--)
		v = (v << 1) | get_bit(b, pos++);
	return v;
}
static void copy_bytes(uint8_t *out, unsigned *pos, const uint8_t *in, unsigned nbytes)
{
	for (unsigned i = 0; i < nbytes; i++)
		put_bits(out, pos, in[i], 8);
}

// ── Clause 7 ──
// CRC7 X^7+X^3+1 and CRC8 X^8+X^2+X+1, both from zero (polynomial division of the data followed by n zero bits)
static uint8_t crc_bits(const uint8_t *b, unsigned nbits, unsigned width, uint8_t poly)
{
	uint8_t top = (uint8_t)(1u << (width - 1)), mask = (uint8_t)((1u << width) - 1u), r = 0;
	for (unsigned i = 0; i < nbits; i++) {
		unsigned fb = ((r & top) ? 1u : 0u) ^ get_bit(b, i);
		r = (uint8_t)((r << 1) & mask);
		if (fb)
			r ^= poly;
	}
	return r;
}
static uint16_t ham_encode(uint8_t d)
{
	uint8_t p = 0;
	for (unsigned j = 0; j < 8; j++)
		if (d & (0x80u >> j))
			p ^= HAM_COL[j];
	return (uint16_t)((d << 4) | p);
}
// Corrects one bit error. False: an uncorrectable word
static bool ham_decode(uint16_t w, uint8_t *d)
{
	uint8_t s = 0;
	for (unsigned j = 0; j < 12; j++)
		if (w & (0x800u >> j))
			s ^= HAM_COL[j];
	if (s) {
		unsigned j = 0;
		while (j < 12 && HAM_COL[j] != s)
			j++;
		if (j == 12)
			return false;
		w ^= (uint16_t)(0x800u >> j);
	}
	*d = (uint8_t)(w >> 4);
	return true;
}
// PN9 X^9+X^5+1, preset to all ones at the start of each field
static void scramble(uint8_t *b, unsigned start, unsigned nbits)
{
	uint16_t pn = 0x1FF;
	for (unsigned i = 0; i < nbits; i++) {
		put_bit(b, start + i, get_bit(b, start + i) ^ (pn & 1u));
		pn = (uint16_t)((pn >> 1) | (((pn ^ (pn >> 4)) & 1u) << 8));
	}
}
// nbytes data bytes -> Hamming words, written by columns into a 12 x nbytes matrix and read by rows (tables 7.3, 7.4):
// air bit k is bit k / nbytes of word k % nbytes
static void ham_interleave(uint8_t *out, unsigned pos, const uint8_t *data, unsigned nbytes)
{
	uint16_t w[10];
	for (unsigned i = 0; i < nbytes; i++)
		w[i] = ham_encode(data[i]);
	for (unsigned k = 0; k < 12 * nbytes; k++)
		put_bit(out, pos + k, (w[k % nbytes] >> (11 - k / nbytes)) & 1u);
}
static bool deinterleave_ham(const uint8_t *air, unsigned nbytes, uint8_t *data)
{
	uint8_t buf[15];
	memcpy(buf, air, (12 * nbytes) / 8);
	scramble(buf, 0, 12 * nbytes);
	for (unsigned i = 0; i < nbytes; i++) {
		uint16_t w = 0;
		for (unsigned r = 0; r < 12; r++)
			w = (uint16_t)((w << 1) | get_bit(buf, r * nbytes + i));
		if (!ham_decode(w, &data[i]))
			return false;
	}
	return true;
}

// ── Annex A, clause 6.1.5.1 ──
uint32_t dpmr_id_from_dial(const char *s)
{
	static const uint32_t w[7] = { 1464100, 146410, 14641, 1331, 121, 11, 1 };
	if (s == NULL || strlen(s) != 7)
		return 0;
	if (strcmp(s, "*******") == 0)
		return DPMR_ID_ALL;
	if (s[0] >= '0' && s[0] <= '9' && strcmp(s + 1, "******") == 0)
		return 0xF8339Cu + (uint32_t)(s[0] - '0');	// all call within a prefix (table A.3)
	uint32_t id = 0;
	for (unsigned i = 0; i < 7; i++) {
		unsigned v;
		if (s[i] >= '0' && s[i] <= '9')
			v = (unsigned)(s[i] - '0');
		else if (s[i] == '*' && i >= 3)
			v = 10;
		else
			return 0;
		id += v * w[i];
	}
	return id & 0xFFFFFFu;
}

// The inverse of the B2 mapping (dpmr.h)
bool dpmr_dial_from_id(uint32_t id, char out[8])
{
	static const uint32_t w[7] = { 1464100, 146410, 14641, 1331, 121, 11, 1 };
	if (id == DPMR_ID_ALL) {
		memcpy(out, "*******", 8);
		return true;
	}
	if (id >= 0xF8339Cu && id < 0xF8339Cu + 10u) {
		out[0] = (char)('0' + (id - 0xF8339Cu));
		memcpy(out + 1, "******", 7);
		return true;
	}
	for (unsigned i = 0; i < 7; i++) {
		uint32_t v = id / w[i];
		if (v > 10u || (v == 10u && i < 3))
			return false;
		out[i] = v == 10u ? '*' : (char)('0' + v);
		id -= v * w[i];
	}
	out[7] = 0;
	return true;
}

uint8_t dpmr_cc_from_hz(uint32_t hz, bool raster_6k25)
{
	// 64 x (f mod 0,4 MHz) = (hz mod 400000) / 6250; on a 6,25 kHz raster minus 0,5 (the channel sits half a step up)
	uint32_t r = hz % 400000u;
	if (raster_6k25)
		r = r >= 3125u ? r - 3125u : r + 400000u - 3125u;
	return (uint8_t)((r + 3125u) / 6250u & 63u);
}

// ── Frames ──
unsigned dpmr_preamble(uint8_t *out, unsigned bits)
{
	memset(out, 0x5F, bits / 8);
	return bits / 8 * 8;
}

// MI: 72 bits + CRC8, Hamming, 12 x 10 interleave, scrambled (clause 7.6)
static void put_mi(uint8_t *out, unsigned pos, const dpmr_mi_t *mi)
{
	uint8_t d[10] = {0};
	unsigned p = 0;
	put_bits(d, &p, mi->mt, 4);
	put_bits(d, &p, mi->called & 0xFFFFFFu, 24);	// ID0 + 1
	put_bits(d, &p, mi->calling & 0xFFFFFFu, 24);	// ID2 + 3
	put_bits(d, &p, mi->mode, 3);
	put_bits(d, &p, mi->version, 2);
	put_bits(d, &p, mi->format, 2);
	put_bits(d, &p, mi->emergency ? 1u : 0u, 1);	// EP
	put_bits(d, &p, 0, 1);				// PM: N/A
	put_bits(d, &p, mi->mi_type, 3);
	put_bits(d, &p, mi->mi_det, 8);
	put_bits(d, &p, crc_bits(d, 72, 8, 0x07), 8);
	ham_interleave(out, pos, d, 10);
	scramble(out, pos, 120);
}

static unsigned put_header(uint8_t out[DPMR_HEADER_BITS / 8], uint8_t cc, const dpmr_mi_t *mi)
{
	unsigned pos = 0;
	copy_bytes(out, &pos, FS1, 6);
	put_mi(out, pos, mi);
	pos += 120;
	copy_bytes(out, &pos, CC_TABLE[cc & 63u], 3);
	put_mi(out, pos, mi);
	return pos + 120;
}

// Communications_Start, voice, standard TCH; MI_TYPE and MI_DET: N/A
static dpmr_mi_t start_mi(const dpmr_tx_cfg_t *cfg)
{
	return (dpmr_mi_t){ .called = cfg->called, .calling = cfg->calling, .format = cfg->all_call ? 0u : 1u,
			    .emergency = cfg->emergency };
}

unsigned dpmr_header(uint8_t out[DPMR_HEADER_BITS / 8], const dpmr_tx_cfg_t *cfg)
{
	dpmr_mi_t mi = start_mi(cfg);

	return put_header(out, cfg->cc, &mi);
}

// sld: the slow data's two bytes, each with its CONT bit; 0 and mode, version 0 in a standard call
static unsigned put_payload(uint8_t out[DPMR_FRAME_BITS / 8], const dpmr_tx_cfg_t *cfg, unsigned fn,
			    const uint8_t tch[4][DPMR_TCH_BYTES], uint8_t mode, uint8_t version, uint32_t sld)
{
	unsigned pos = 0;
	fn &= 3u;
	copy_bytes(out, &pos, (fn & 1u) ? CC_TABLE[cfg->cc & 63u] : FS2, 3);
	// CCH, clause 11.1: FN, a quarter of the two IDs, M, V, F, EP, RSVD, SLD (41 bits), CRC7
	uint32_t id = fn < 2 ? cfg->called : cfg->calling;
	uint8_t d[6] = {0};
	unsigned p = 0;
	put_bits(d, &p, fn, 2);
	put_bits(d, &p, (fn & 1u) ? id & 0xFFFu : (id >> 12) & 0xFFFu, 12);
	put_bits(d, &p, mode, 3);
	put_bits(d, &p, version, 2);
	put_bits(d, &p, cfg->all_call ? 0u : 1u, 2);
	put_bits(d, &p, cfg->emergency ? 1u : 0u, 1);
	put_bits(d, &p, 0, 1);
	put_bits(d, &p, sld, 18);
	put_bits(d, &p, crc_bits(d, 41, 7, 0x09), 7);
	ham_interleave(out, pos, d, 6);
	scramble(out, pos, 72);
	pos += 72;
	for (unsigned i = 0; i < 4; i++)
		copy_bytes(out, &pos, tch[i], DPMR_TCH_BYTES);
	return pos;
}

unsigned dpmr_payload(uint8_t out[DPMR_FRAME_BITS / 8], const dpmr_tx_cfg_t *cfg, unsigned fn,
		      const uint8_t tch[4][DPMR_TCH_BYTES])
{
	return put_payload(out, cfg, fn, tch, 0, 0, 0);
}

unsigned dpmr_end(uint8_t out[DPMR_END_BITS / 8])
{
	unsigned pos = 0;
	copy_bytes(out, &pos, FS3, 3);
	// END: ET normal, no ARQ, Tx_Wait 0, STAT and RSVD 0 (table 10.5), CRC7; three Hamming words sent twice (clause 7.7)
	uint8_t d[3] = {0};
	unsigned p = 0;
	put_bits(d, &p, 0, 17);
	put_bits(d, &p, crc_bits(d, 17, 7, 0x09), 7);
	for (unsigned i = 0; i < 3; i++)
		put_bits(out, &pos, ham_encode(d[i]), 12);
	for (unsigned i = 0; i < 3; i++)
		put_bits(out, &pos, ham_encode(d[i]), 12);
	scramble(out, 24, 72);
	return pos;
}

// ── Decoders ──
bool dpmr_cch_decode(const uint8_t air[9], dpmr_cch_t *out)
{
	uint8_t d[6];
	if (!deinterleave_ham(air, 6, d) || crc_bits(d, 48, 7, 0x09) != 0)
		return false;
	out->fn = (uint8_t)get_bits(d, 0, 2);
	out->id12 = (uint16_t)get_bits(d, 2, 12);
	out->mode = (uint8_t)get_bits(d, 14, 3);
	out->version = (uint8_t)get_bits(d, 17, 2);
	out->format = (uint8_t)get_bits(d, 19, 2);
	out->emergency = get_bits(d, 21, 1) != 0;
	out->sld = get_bits(d, 23, 18);
	return true;
}

bool dpmr_mi_decode(const uint8_t air[15], dpmr_mi_t *out)
{
	uint8_t d[10];
	if (!deinterleave_ham(air, 10, d) || crc_bits(d, 80, 8, 0x07) != 0)
		return false;
	out->mt = (uint8_t)get_bits(d, 0, 4);
	out->called = get_bits(d, 4, 24);
	out->calling = get_bits(d, 28, 24);
	out->mode = (uint8_t)get_bits(d, 52, 3);
	out->version = (uint8_t)get_bits(d, 55, 2);
	out->format = (uint8_t)get_bits(d, 57, 2);
	out->emergency = get_bits(d, 59, 1) != 0;
	out->mi_type = (uint8_t)get_bits(d, 61, 3);
	out->mi_det = (uint8_t)get_bits(d, 64, 8);
	return true;
}

// ── Transmit state machine ──
enum { TX_HEAD, TX_KEY, TX_SF, TX_END, TX_DONE };

#if CONFIG_DPMR_AES
static bool tx_aes(const dpmr_tx_t *t) { return t->key != NULL; }

// The call's header says manufacturer specific content and that a key header follows
static void aes_header(dpmr_tx_t *t, uint8_t *out)
{
	dpmr_mi_t mi = start_mi(&t->cfg);

	mi.mode = 1;		// voice with slow data
	mi.version = DPMR_VERSION_MFR;
	mi.mi_type = DPMR_AES_MI_TYPE;
	mi.mi_det = DPMR_AES_ALG;
	if (t->state == TX_KEY) {
		mi.mt = DPMR_AES_KEY_MT;
		mi.called = (uint32_t)t->pi.alg << 16 | (uint32_t)t->pi.key_id << 8 | t->pi.mi >> 24;
		mi.calling = t->pi.mi & 0xFFFFFFu;
	}
	put_header(out, t->cfg.cc, &mi);
}

// A superframe starts: its MI, inside the reservation. False: none left, the call can't go on
static bool aes_superframe(dpmr_tx_t *t)
{
	if (t->seq->tx_mi != t->first_mi || t->sf >= t->seq->left || t->sf >= DMR_AES_SF_MAX)
		return false;
	if (t->sf)
		t->pi.mi = dmrAesMiNext(t->pi.mi);
	t->seq->tx_used = ++t->sf;	// used from its first frame: a cut-short one counts
	return true;
}

// The head of a frame: its key stream, and two bytes of what the superframe announces (the next one's MI)
static void aes_payload(dpmr_tx_t *t, const uint8_t tch[4][DPMR_TCH_BYTES])
{
	dpmr_pi_t next = t->pi;
	uint8_t w[DPMR_AES_WIRE_BYTES];

	next.mi = dmrAesMiNext(next.mi);
	dpmr_aes_wire(w, &next);
	dpmr_aes_keystream(t->key, t->pi.mi, t->fn, t->ks);
	put_payload(t->block, &t->cfg, t->fn, tch, 1, DPMR_VERSION_MFR,
		    (uint32_t)w[2 * t->fn] << 9 | (t->fn == 3 ? 0x100u : 0u) | w[2 * t->fn + 1]);
}
#else
static bool tx_aes(const dpmr_tx_t *t) { (void)t; return false; }
#endif

static void tx_block(dpmr_tx_t *t, uint8_t state)
{
	t->state = state;
	t->sent = 0;
	t->nvoice = 0;
	switch (state) {
	case TX_HEAD:
	case TX_KEY:
		dpmr_preamble(t->block, DPMR_PREAMBLE_BITS);
		dpmr_header(t->block + DPMR_PREAMBLE_BITS / 8, &t->cfg);
#if CONFIG_DPMR_AES
		if (tx_aes(t))
			aes_header(t, t->block + DPMR_PREAMBLE_BITS / 8);
#endif
		t->nsyms = t->ready = DPMR_BLOCK_SYMS;
		break;
	case TX_SF:
		// FS2/CC and the CCH go with the first TCH: nothing of a frame is on air before its voice
		t->nsyms = DPMR_FRAME_BITS / 2;
		t->ready = 0;
		break;
	case TX_END:
		dpmr_end(t->block);
		t->nsyms = t->ready = DPMR_END_BITS / 2;
		break;
	default:
		t->nsyms = t->ready = 0;
		break;
	}
}

void dpmr_tx_begin(dpmr_tx_t *t, const dpmr_tx_cfg_t *cfg)
{
	memset(t, 0, sizeof *t);
	t->cfg = *cfg;
	tx_block(t, TX_HEAD);
}

#if CONFIG_DPMR_AES
bool dpmr_tx_begin_aes(dpmr_tx_t *t, const dpmr_tx_cfg_t *cfg, const aes256_ctx_t *key, uint8_t key_id, dmrAesSeq_t *seq,
		       const uint8_t silence[DPMR_TCH_BYTES])
{
	memset(t, 0, sizeof *t);
	t->state = TX_DONE;
	if (!key || !seq || !seq->tx_mi || !seq->left)
		return false;
	t->cfg = *cfg;
	t->key = key;
	t->seq = seq;
	memcpy(t->quiet, silence, DPMR_TCH_BYTES);
	t->first_mi = seq->tx_mi;
	t->pi = (dpmr_pi_t){ DPMR_AES_ALG, key_id, seq->tx_mi };
	tx_block(t, TX_HEAD);
	return true;
}
#endif

uint16_t dpmr_tx_ready(const dpmr_tx_t *t, uint16_t *first)
{
	*first = t->sent;
	return (uint16_t)(t->ready - t->sent);
}

const uint8_t *dpmr_tx_syms(const dpmr_tx_t *t)
{
	return t->block;
}

void dpmr_tx_sent(dpmr_tx_t *t, uint16_t n)
{
	t->sent = (uint16_t)(t->sent + n);
	if (t->sent < t->nsyms || t->state == TX_DONE)
		return;
	switch (t->state) {
	case TX_HEAD:
	case TX_KEY:
		t->fn = 0;
		tx_block(t, t->ending ? TX_END : tx_aes(t) && t->state == TX_HEAD ? TX_KEY : TX_SF);
		break;
	case TX_SF:
		t->fn = (uint8_t)((t->fn + 1u) & 3u);
		// An item is whole superframes (clause 11.1.1): the end waits for frame 4
		tx_block(t, t->ending && t->fn == 0 ? TX_END : TX_SF);
		// The rest of an ended superframe is silence
		if (t->state == TX_SF && t->ending)
			while (dpmr_tx_voice(t, t->silence))
				;
		break;
	default:
		tx_block(t, TX_DONE);
		break;
	}
}

bool dpmr_tx_wants_voice(const dpmr_tx_t *t)
{
	return t->state == TX_SF && t->nvoice < 4;
}

bool dpmr_tx_voice(dpmr_tx_t *t, const uint8_t tch[DPMR_TCH_BYTES])
{
	if (!dpmr_tx_wants_voice(t))
		return false;
#if CONFIG_DPMR_AES
	if (tx_aes(t) && t->fn == 0 && t->nvoice == 0 && !aes_superframe(t)) {
		t->ending = true;
		tx_block(t, TX_END);
		return false;
	}
#endif
	t->nvoice++;
	if (t->nvoice == 1) {
		// The frame's head: FS2 or CC and the CCH; the TCH bytes are written as they come
		uint8_t silent[4][DPMR_TCH_BYTES] = {{0}};
#if CONFIG_DPMR_AES
		if (tx_aes(t))
			aes_payload(t, (const uint8_t (*)[DPMR_TCH_BYTES])silent);
		else
#endif
			dpmr_payload(t->block, &t->cfg, t->fn, (const uint8_t (*)[DPMR_TCH_BYTES])silent);
	}
	uint8_t *at = t->block + 12 + (t->nvoice - 1u) * DPMR_TCH_BYTES;
	memcpy(at, tch, DPMR_TCH_BYTES);
#if CONFIG_DPMR_AES
	// (a frame whose FEC is no good would go out as it is, in the clear: silence instead, which always encrypts)
	const uint8_t *ks = t->ks + (t->nvoice - 1u) * DPMR_AES_TCH_KS;
	if (tx_aes(t) && !dpmr_aes_tch(ks, at)) {
		memcpy(at, t->quiet, DPMR_TCH_BYTES);
		if (!dpmr_aes_tch(ks, at))
			memset(at, 0, DPMR_TCH_BYTES);
	}
#endif
	t->ready = (uint16_t)(48u + 36u * t->nvoice);
	return true;
}

void dpmr_tx_end(dpmr_tx_t *t, const uint8_t silence[DPMR_TCH_BYTES])
{
	t->ending = true;
	memcpy(t->silence, silence, DPMR_TCH_BYTES);
	// Frame 1 of a superframe with nothing on air yet: the End frame goes right after the superframe before
	if (t->state == TX_SF && t->fn == 0 && t->sent == 0 && t->nvoice == 0) {
		tx_block(t, TX_END);
		return;
	}
	while (dpmr_tx_voice(t, silence))
		;
}

bool dpmr_tx_done(const dpmr_tx_t *t)
{
	return t->state == TX_DONE;
}
