// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// OOK remote control codes (ook.h, docs/spec/ook.md)
#include <string.h>
#include "ook/ook.h"

#define SYNC_CHIPS	32u	// one on, 31 off

const uint32_t ook_freqs[OOK_FREQS] = { 418000000u, 433420000u, 433920000u, 433930000u };

void ook_mem_default(ook_mem_t *m, uint32_t hz)
{
	memset(m, 0, sizeof *m);
	m->hz = hz;
	m->proto = OOK_EV1527;
	m->nbits = 24;
	m->te_us = OOK_TE_DEFAULT_US;
}

static uint8_t width(const ook_mem_t *m)	// the code's bits
{
	return m->proto == OOK_PT2262 ? (uint8_t)(2u * OOK_TRITS) : m->nbits;
}

bool ook_mem_valid(ook_mem_t *m)
{
	if (m->proto >= OOK_PROTOS)
		m->proto = OOK_EV1527;
	if (m->proto == OOK_EV1527)
		m->nbits = 24;
	else if (m->proto == OOK_PT2262)
		m->nbits = OOK_TRITS;
	else if (m->nbits < 1u || m->nbits > OOK_BITS_MAX)
		m->nbits = m->nbits < 1u ? 1u : OOK_BITS_MAX;
	if (m->te_us < OOK_TE_MIN_US)
		m->te_us = OOK_TE_MIN_US;
	if (m->te_us > OOK_TE_MAX_US)
		m->te_us = OOK_TE_MAX_US;
	uint8_t w = width(m);
	if (w < 32u)
		m->code &= (1u << w) - 1u;
	if (m->proto == OOK_PT2262) {
		for (uint8_t i = 0; i < OOK_TRITS; i++)
			if (ook_symbol(m, i) > OOK_TRIT_F)
				ook_set_symbol(m, i, OOK_TRIT_F);	// 3 is no trit: open
	}
	m->name[OOK_NAME_LEN] = 0;
	return m->hz != 0;
}

uint8_t ook_symbols(const ook_mem_t *m)
{
	return m->proto == OOK_PT2262 ? (uint8_t)OOK_TRITS : m->nbits;
}

uint8_t ook_symbol(const ook_mem_t *m, uint8_t i)
{
	if (m->proto == OOK_PT2262)
		return (uint8_t)((m->code >> (2u * (OOK_TRITS - 1u - i))) & 3u);
	return (uint8_t)((m->code >> (m->nbits - 1u - i)) & 1u);
}

void ook_set_symbol(ook_mem_t *m, uint8_t i, uint8_t v)
{
	if (m->proto == OOK_PT2262) {
		unsigned sh = 2u * (OOK_TRITS - 1u - i);
		m->code = (m->code & ~(3u << sh)) | ((uint32_t)(v & 3u) << sh);
	} else {
		unsigned sh = m->nbits - 1u - i;
		m->code = (m->code & ~(1u << sh)) | ((uint32_t)(v & 1u) << sh);
	}
}

static void put(uint8_t *out, uint16_t *n, uint8_t pattern, uint8_t len)	// len chips of pattern, MSB first
{
	for (uint8_t k = 0; k < len; k++, (*n)++) {
		uint8_t bit = (uint8_t)((pattern >> (len - 1u - k)) & 1u);
		if (bit)
			out[*n >> 3] |= (uint8_t)(0x80u >> (*n & 7u));
		else
			out[*n >> 3] &= (uint8_t)~(0x80u >> (*n & 7u));
	}
}

uint16_t ook_chips(const ook_mem_t *m, uint8_t out[OOK_CHIPS_MAX / 8])
{
	ook_mem_t v = *m;
	uint16_t n = 0;

	if (!ook_mem_valid(&v))
		return 0;
	memset(out, 0, OOK_CHIPS_MAX / 8);
	for (uint8_t i = 0; i < ook_symbols(&v); i++) {
		uint8_t s = ook_symbol(&v, i);
		if (v.proto == OOK_PT2262)
			put(out, &n, s == OOK_TRIT_0 ? 0x88u : s == OOK_TRIT_1 ? 0xEEu : 0x8Eu, 8);
		else
			put(out, &n, s ? 0x0Eu : 0x08u, 4);
	}
	put(out, &n, 1u, 1);
	n = (uint16_t)(n + SYNC_CHIPS - 1u);	// the sync's 31 off chips: zero already
	return n;
}

uint32_t ook_frame_us(const ook_mem_t *m)
{
	ook_mem_t v = *m;
	if (!ook_mem_valid(&v))
		return 0;
	uint32_t chips = v.proto == OOK_PT2262 ? 8u * OOK_TRITS : 4u * v.nbits;
	return (chips + SYNC_CHIPS) * v.te_us;
}

uint8_t ook_rec_encode(const ook_mem_t *m, uint8_t out[OOK_REC_MAX])
{
	uint8_t n = (uint8_t)strnlen(m->name, OOK_NAME_LEN);
	out[0] = OOK_REC_VERSION;
	out[1] = m->proto;
	out[2] = m->nbits;
	out[3] = (uint8_t)m->te_us;
	out[4] = (uint8_t)(m->te_us >> 8);
	for (unsigned i = 0; i < 4; i++) {
		out[5 + i] = (uint8_t)(m->hz >> (8 * i));
		out[9 + i] = (uint8_t)(m->code >> (8 * i));
	}
	out[13] = out[14] = 0;		// reserved
	memcpy(out + OOK_REC_HEAD, m->name, n);
	return (uint8_t)(OOK_REC_HEAD + n);
}

bool ook_rec_decode(const uint8_t *b, int len, ook_mem_t *m)
{
	if (len < (int)OOK_REC_HEAD || b[0] < 1u)
		return false;
	memset(m, 0, sizeof *m);
	m->proto = b[1];
	m->nbits = b[2];
	m->te_us = (uint16_t)(b[3] | (b[4] << 8));
	for (unsigned i = 0; i < 4; i++) {
		m->hz |= (uint32_t)b[5 + i] << (8 * i);
		m->code |= (uint32_t)b[9 + i] << (8 * i);
	}
	int n = len - (int)OOK_REC_HEAD;
	if (n > (int)OOK_NAME_LEN)
		n = OOK_NAME_LEN;
	memcpy(m->name, b + OOK_REC_HEAD, (size_t)n);
	m->name[n] = 0;
	return ook_mem_valid(m);
}
