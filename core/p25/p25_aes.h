// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// P25 AES-256 voice (ALGID 0x84, docs/spec/p25-aes.md): the keys a channel's system holds, the key stream
// of a superframe in output feedback mode, and where each voice frame takes its bytes of it.
//
// A superframe's key stream (an LDU1 and the LDU2 after it, or a Phase 2 superframe) starts from a 128-bit IV: the
// 64-bit message indicator (MI) the call sent for it, followed by the next 64 bits of the MI's LFSR. The MI of the
// next superframe is the LFSR 64 steps on, so a missed one is worked out from the last.
//
// No RTOS calls, no allocation: the call layer runs it in the receiver's task, its memory is the caller's.
#ifndef RFOUNDRY_P25_AES_H
#define RFOUNDRY_P25_AES_H

#include <stdbool.h>
#include <stdint.h>
#include "crypto/aes256.h"

#define P25_ALGID_AES256	0x84
#define P25_AES_KEYS		4	// keys of one system held at a time (one per key ID)
#define P25_AES_KS_BYTES	256u	// a superframe's key stream: 16 blocks, the first skipped

typedef struct {
	uint16_t kid;
	uint8_t key[AES256_KEY_BYTES];
} p25_aes_key_t;

typedef struct p25_aes {
	uint64_t mi;		// the superframe's message indicator (first: no padding before it)
	p25_aes_key_t keys[P25_AES_KEYS];
	aes256_ctx_t aes;	// round keys of keys[keyed]
	uint8_t iv[16];
	uint8_t blk[16];	// the key stream's block blk_n - 1
	int8_t keyed;		// -1: none
	uint8_t keys_n;		// keys[] held, from the first
	uint8_t blk_n;		// blocks of the superframe's key stream made (0: none yet)
} p25_aes_t;	// (p25.h's struct p25_aes)

// No keys, no superframe
void p25_aes_clear(p25_aes_t *a);
// Holds key for key ID kid (32 octets); false when all slots hold other key IDs
bool p25_aes_add(p25_aes_t *a, uint16_t kid, const uint8_t key[AES256_KEY_BYTES]);
// The key for kid made current; false when none is held
bool p25_aes_use(p25_aes_t *a, uint16_t kid);
// Wipes the keys and the round keys
void p25_aes_wipe(p25_aes_t *a);

// The message indicator of the next superframe (64 LFSR steps), and of the one before
uint64_t p25_mi_next(uint64_t mi);
uint64_t p25_mi_prev(uint64_t mi);
// The 64-bit MI from the 9 octets a header or an encryption sync carries (its first 8, most significant first)
uint64_t p25_mi_get(const uint8_t mi9[9]);
// The 128-bit IV of a superframe whose MI is mi
void p25_aes_iv(uint64_t mi, uint8_t iv[16]);

// A superframe starts: its key stream from mi (the current key's)
void p25_aes_start(p25_aes_t *a, uint64_t mi);
// XOR the superframe's key stream bytes off .. off + n - 1 onto buf. Calls should go forward through the key stream:
// one that goes back makes it again from the start
void p25_aes_apply(p25_aes_t *a, uint16_t off, uint8_t *buf, uint16_t n);
// Where Phase 1 voice frame n (0..8) of an LDU1 or LDU2 starts in its superframe's key stream: 11 octets a frame, an
// LDU1's from octet 27 (after the skipped block and 11 octets), an LDU2's from 128 (right after the LDU1's), and the
// last frame of each 2 octets further on
uint16_t p25_aes_ldu_offset(bool ldu2, uint8_t n);
// Where an LDU's two low speed data octets take theirs: between its last two voice frames
uint16_t p25_aes_lsd_offset(bool ldu2);
// The 9 octets of a header or an encryption sync from the MI (the last one is 0)
void p25_mi_put(uint8_t mi9[9], uint64_t mi);

// Phase 2: AMBE+2 frame n (0..17) of a superframe (four 4V bursts and a 2V, counted from the first 4V after a 2V)
// takes 7 octets of its key stream from octet 16 on, the first 49 bits; bits holds the frame's 49 parameter bits,
// one a byte (ambeFec.h)
#define P25_AES_P2_FRAMES	18
void p25_aes_p2_frame(p25_aes_t *a, uint8_t n, uint8_t bits[49]);

#endif
