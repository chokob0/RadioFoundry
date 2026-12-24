// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// P25 AES-256 voice (p25_aes.h, docs/spec/p25-aes.md). The IV expansion and the key stream layout follow
// the ISC-licensed DSD-FME decoder's description of them; the code is our own, its output checked against DSD-FME's.

#include <string.h>
#include "p25/p25_aes.h"

// The MI's LFSR: C(x) = x^64 + x^62 + x^46 + x^38 + x^27 + x^15 + 1, the register shifted left, its new bit at bit 0
static uint64_t lfsr_step(uint64_t r)
{
	uint64_t b = ((r >> 63) ^ (r >> 61) ^ (r >> 45) ^ (r >> 37) ^ (r >> 26) ^ (r >> 14)) & 1u;

	return r << 1 | b;
}

uint64_t p25_mi_next(uint64_t mi)
{
	for (int i = 0; i < 64; i++)
		mi = lfsr_step(mi);
	return mi;
}

// One step back: the bit shifted out (63 of the old register) is the feedback bit, bit 0 of the new one, XORed with
// the other taps (62, 46, 38, 27 and 15 of the new register, 61, 45, 37, 26 and 14 of the old)
static uint64_t lfsr_back(uint64_t r)
{
	uint64_t top = (r ^ (r >> 62) ^ (r >> 46) ^ (r >> 38) ^ (r >> 27) ^ (r >> 15)) & 1u;

	return r >> 1 | top << 63;
}

uint64_t p25_mi_prev(uint64_t mi)
{
	for (int i = 0; i < 64; i++)
		mi = lfsr_back(mi);
	return mi;
}

uint64_t p25_mi_get(const uint8_t mi9[9])
{
	uint64_t mi = 0;

	for (int i = 0; i < 8; i++)
		mi = mi << 8 | mi9[i];
	return mi;
}

void p25_mi_put(uint8_t mi9[9], uint64_t mi)
{
	for (int i = 0; i < 8; i++)
		mi9[i] = (uint8_t)(mi >> (56 - 8 * i));
	mi9[8] = 0;
}

void p25_aes_iv(uint64_t mi, uint8_t iv[16])
{
	uint64_t r = mi, ext = 0;

	for (int i = 0; i < 64; i++) {
		r = lfsr_step(r);
		ext = ext << 1 | (r & 1u);
	}
	for (int i = 0; i < 8; i++) {
		iv[i] = (uint8_t)(mi >> (56 - 8 * i));
		iv[8 + i] = (uint8_t)(ext >> (56 - 8 * i));
	}
}

void p25_aes_clear(p25_aes_t *a)
{
	p25_aes_wipe(a);
}

void p25_aes_wipe(p25_aes_t *a)
{
	volatile uint8_t *p = (volatile uint8_t *)a;

	for (size_t i = 0; i < sizeof *a; i++)
		p[i] = 0;
	a->keyed = -1;
}

bool p25_aes_add(p25_aes_t *a, uint16_t kid, const uint8_t key[AES256_KEY_BYTES])
{
	int free = a->keys_n;

	for (int i = 0; i < a->keys_n; i++)
		if (a->keys[i].kid == kid) {
			free = i;	// the same key ID again: replaced
			break;
		}
	if (free >= P25_AES_KEYS)
		return false;
	if (free == a->keys_n)
		a->keys_n++;
	a->keys[free].kid = kid;
	memcpy(a->keys[free].key, key, AES256_KEY_BYTES);
	if (a->keyed == free)
		a->keyed = -1;	// its round keys are stale
	return true;
}

bool p25_aes_use(p25_aes_t *a, uint16_t kid)
{
	if (a->keyed >= 0 && a->keys[a->keyed].kid == kid)
		return true;
	for (int i = 0; i < a->keys_n; i++) {
		if (a->keys[i].kid == kid) {
			aes256Init(&a->aes, a->keys[i].key);
			a->keyed = (int8_t)i;
			a->blk_n = 0;
			return true;
		}
	}
	a->keyed = -1;
	return false;
}

void p25_aes_start(p25_aes_t *a, uint64_t mi)
{
	a->mi = mi;
	p25_aes_iv(mi, a->iv);
	a->blk_n = 0;
}

void p25_aes_apply(p25_aes_t *a, uint16_t off, uint8_t *buf, uint16_t n)
{
	if (a->keyed < 0)
		return;
	for (uint16_t i = 0; i < n; i++, off++) {
		uint8_t want = (uint8_t)(off / AES256_BLOCK_BYTES + 1u);	// blocks it takes to reach off

		if (off >= P25_AES_KS_BYTES)
			return;
		if (want < a->blk_n)
			a->blk_n = 0;	// gone back: again from the IV
		while (a->blk_n < want) {
			aes256Encrypt(&a->aes, a->blk_n ? a->blk : a->iv, a->blk);
			a->blk_n++;
		}
		buf[i] ^= a->blk[off % AES256_BLOCK_BYTES];
	}
}

uint16_t p25_aes_ldu_offset(bool ldu2, uint8_t n)
{
	return (uint16_t)(AES256_BLOCK_BYTES + (ldu2 ? 101u : 0u) + 11u + 11u * n + (n == 8 ? 2u : 0u));
}

uint16_t p25_aes_lsd_offset(bool ldu2)
{
	return (uint16_t)(p25_aes_ldu_offset(ldu2, 8) - 2u);
}

void p25_aes_p2_frame(p25_aes_t *a, uint8_t n, uint8_t bits[49])
{
	uint8_t ks[7] = { 0 };

	if (n >= P25_AES_P2_FRAMES)
		return;
	p25_aes_apply(a, (uint16_t)(AES256_BLOCK_BYTES + 7u * n), ks, sizeof ks);
	for (int i = 0; i < 49; i++)
		bits[i] ^= (uint8_t)((ks[i >> 3] >> (7 - (i & 7))) & 1u);
}
