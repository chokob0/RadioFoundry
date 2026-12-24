// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// NXDN AES-256 voice (cipher 3, NXDN TS 1-D 7.2; docs/spec/nxdn.md 5.1): the session's IV from its 64-bit seed and the
// OFB key stream on the vocoder's 49 bits. From RadioFoundry pull request 2015 (dB-SPL)
#ifndef RFOUNDRY_NXDN_AES_H
#define RFOUNDRY_NXDN_AES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "crypto/aes256.h"

typedef struct {
	const aes256_ctx_t *key;
	uint8_t block[AES256_BLOCK_BYTES];
	uint16_t position;	// of the session's key stream, bits
} nxdn_ofb_t;

// The seed of the session after (the LFSR 64 steps on, the same as P25's MI)
uint64_t nxdn_aes_next_seed(uint64_t seed);
uint64_t nxdn_aes_read_seed(const uint8_t wire[8]);
void nxdn_aes_write_seed(uint8_t wire[8], uint64_t seed);
void nxdn_aes_start(nxdn_ofb_t *ofb, const aes256_ctx_t *key, uint64_t seed);
// Encrypt or decrypt voice channel slot (0..3) of frame (0..7) of the session, in order; false: not that, or its FEC
// failed (ehr then as it was)
bool nxdn_aes_voice(nxdn_ofb_t *ofb, uint8_t frame, uint8_t slot, uint8_t ehr[9]);
void nxdn_aes_wipe(void *p, size_t n);

#endif
