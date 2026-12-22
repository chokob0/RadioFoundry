// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AES-256 (FIPS-197), encryption only: every mode's encryption runs it as a key stream generator (OFB), which needs no
// decryption. No RTOS calls, no allocation. Built with any feature that encrypts voice (Makefile: CRYPTO_AES).
#ifndef RFOUNDRY_CRYPTO_AES256_H
#define RFOUNDRY_CRYPTO_AES256_H

#include <stdint.h>

#define AES256_KEY_BYTES	32
#define AES256_BLOCK_BYTES	16

typedef struct {
	uint8_t rk[240];	// the 15 round keys
} aes256_ctx_t;

void aes256Init(aes256_ctx_t *ctx, const uint8_t key[AES256_KEY_BYTES]);
void aes256Encrypt(const aes256_ctx_t *ctx, const uint8_t in[16], uint8_t out[16]);

#endif
