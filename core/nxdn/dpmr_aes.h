// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// AES-256 voice on dPMR Mode 1 (CONFIG_DPMR_AES, docs/spec/dpmr.md 5). TS 102 658 leaves security out, so this is
// M17Forge's own format: DMR's AES-256 scheme (algorithm 0x25, a 32-bit MI, dmrAes.h) carried in the fields the
// standard leaves to the manufacturer. Not compatible with any other make's dPMR encryption.
#ifndef RFOUNDRY_DPMR_AES_H
#define RFOUNDRY_DPMR_AES_H

#include <stdbool.h>
#include <stdint.h>
#include "crypto/aes256.h"

#define DPMR_AES_ALG		0x25u	// DMR's algorithm ID for AES-256; also MI_DET of the call's header
#define DPMR_AES_MI_TYPE	7u	// MI_TYPE of the call's header: a key header follows it
#define DPMR_AES_KEY_MT		15u	// message type of the key header (UDT appended data: means nothing to others here)
#define DPMR_AES_WIRE_BYTES	8u	// what a superframe's SLD fields carry: two bytes a frame
#define DPMR_AES_TCH_KS		7u	// key stream bytes a TCH takes (49 bits used), as a DMR vocoder frame
#define DPMR_AES_FRAME_KS	(4u * DPMR_AES_TCH_KS)

typedef struct {
	uint8_t alg, key_id;
	uint32_t mi;
} dpmr_pi_t;

// A superframe's announcement: algorithm, key ID, MI, CRC-16
void dpmr_aes_wire(uint8_t w[DPMR_AES_WIRE_BYTES], const dpmr_pi_t *pi);
bool dpmr_aes_unwire(const uint8_t w[DPMR_AES_WIRE_BYTES], dpmr_pi_t *pi);
// The key stream of frame fn (0..3) of the superframe whose MI is mi
void dpmr_aes_keystream(const aes256_ctx_t *key, uint32_t mi, uint8_t fn, uint8_t ks[DPMR_AES_FRAME_KS]);
// Encrypt or decrypt one TCH. False: its FEC failed (tch as it was)
bool dpmr_aes_tch(const uint8_t ks[DPMR_AES_TCH_KS], uint8_t tch[9]);

#endif
