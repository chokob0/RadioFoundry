// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// NXDN AES-256 voice (nxdn_aes.h). From RadioFoundry pull request 2015 (dB-SPL)
#include "nxdn_aes.h"
#include "dmr/ambe/ambeFec.h"

uint64_t nxdn_aes_next_seed(uint64_t seed)
{
	for (unsigned bit = 0; bit < 64; bit++) {
		uint64_t feedback = (seed >> 63) ^ (seed >> 61) ^ (seed >> 45) ^ (seed >> 37) ^ (seed >> 26) ^ (seed >> 14);

		seed = (seed << 1) | (feedback & 1u);
	}
	return seed;
}

uint64_t nxdn_aes_read_seed(const uint8_t wire[8])
{
	uint64_t seed = 0;

	for (unsigned i = 0; i < 8; i++)
		seed = (seed << 8) | wire[i];
	return seed;
}

void nxdn_aes_write_seed(uint8_t wire[8], uint64_t seed)
{
	for (unsigned i = 0; i < 8; i++)
		wire[i] = (uint8_t)(seed >> (56 - 8 * i));
}

void nxdn_aes_start(nxdn_ofb_t *ofb, const aes256_ctx_t *key, uint64_t seed)
{
	ofb->key = key;
	ofb->position = 0;
	nxdn_aes_write_seed(ofb->block, seed);
	nxdn_aes_write_seed(ofb->block + 8, nxdn_aes_next_seed(seed));
	// The first encryption feeds back into OFB (TS 1-D 7.2)
	aes256Encrypt(key, ofb->block, ofb->block);
	aes256Encrypt(key, ofb->block, ofb->block);
}

static void advance(nxdn_ofb_t *ofb, uint16_t position)
{
	for (unsigned n = ofb->position / 128u; n < position / 128u; n++)
		aes256Encrypt(ofb->key, ofb->block, ofb->block);
	ofb->position = position;
}

bool nxdn_aes_voice(nxdn_ofb_t *ofb, uint8_t frame, uint8_t slot, uint8_t ehr[9])
{
	uint16_t position = (uint16_t)((frame * 4u + slot) * AMBE_PARAM_BITS);
	uint8_t bits[AMBE_PARAM_BITS];
	ambe_fec_result_t fec;

	if (!ofb->key || frame >= 8 || slot >= 4 || position < ofb->position)
		return false;
	ambeFecDecode(ehr, bits, &fec);
	if (fec.c0_failed)
		return false;
	advance(ofb, position);
	for (unsigned i = 0; i < AMBE_PARAM_BITS; i++, position++) {
		bits[i] ^= (ofb->block[(position / 8u) % AES256_BLOCK_BYTES] >> (7u - position % 8u)) & 1u;
		advance(ofb, (uint16_t)(position + 1u));
	}
	ambeFecEncode(bits, ehr);
	return true;
}

void nxdn_aes_wipe(void *p, size_t n)
{
	volatile uint8_t *b = p;

	while (n--)
		*b++ = 0;
}
