// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// AES-256 voice on dPMR Mode 1 (dpmr_aes.h)
#include "nxdn/dpmr_aes.h"
#include "dmr/ambe/ambeFec.h"
#include "dmr/dmrAes.h"

#include <string.h>

// CRC-CCITT with the mask of DMR's PI header
static uint16_t crc16(const uint8_t *b, unsigned n)
{
	uint16_t r = 0;

	while (n--) {
		r ^= (uint16_t)(*b++ << 8);
		for (unsigned i = 0; i < 8; i++)
			r = (uint16_t)((uint16_t)(r << 1) ^ ((r & 0x8000u) ? 0x1021u : 0u));
	}
	return (uint16_t)(~r ^ 0x6969u);
}

void dpmr_aes_wire(uint8_t w[DPMR_AES_WIRE_BYTES], const dpmr_pi_t *pi)
{
	w[0] = pi->alg;
	w[1] = pi->key_id;
	for (unsigned i = 0; i < 4; i++)
		w[2 + i] = (uint8_t)(pi->mi >> (24 - 8 * i));
	uint16_t c = crc16(w, 6);
	w[6] = (uint8_t)(c >> 8);
	w[7] = (uint8_t)c;
}

bool dpmr_aes_unwire(const uint8_t w[DPMR_AES_WIRE_BYTES], dpmr_pi_t *pi)
{
	if (crc16(w, 6) != (uint16_t)(w[6] << 8 | w[7]))
		return false;
	pi->alg = w[0];
	pi->key_id = w[1];
	pi->mi = (uint32_t)w[2] << 24 | (uint32_t)w[3] << 16 | (uint32_t)w[4] << 8 | w[5];
	return pi->mi != 0;
}

void dpmr_aes_keystream(const aes256_ctx_t *key, uint32_t mi, uint8_t fn, uint8_t ks[DPMR_AES_FRAME_KS])
{
	uint8_t block[AES256_BLOCK_BYTES];
	unsigned from = DMR_AES_SF_SKIP_BYTES + (fn & 3u) * DPMR_AES_FRAME_KS, to = from + DPMR_AES_FRAME_KS;

	dmrAesIv(mi, 0, block);
	for (unsigned base = 0; base < to; base += AES256_BLOCK_BYTES) {
		aes256Encrypt(key, block, block);	// OFB
		for (unsigned i = 0; i < AES256_BLOCK_BYTES; i++)
			if (base + i >= from && base + i < to)
				ks[base + i - from] = block[i];
	}
}

bool dpmr_aes_tch(const uint8_t ks[DPMR_AES_TCH_KS], uint8_t tch[9])
{
	uint8_t bits[AMBE_PARAM_BITS];
	ambe_fec_result_t fec;

	ambeFecDecode(tch, bits, &fec);
	if (fec.c0_failed)
		return false;
	for (unsigned i = 0; i < AMBE_PARAM_BITS; i++)
		bits[i] ^= (uint8_t)((ks[i >> 3] >> (7 - (i & 7))) & 1u);
	ambeFecEncode(bits, tch);
	return true;
}
