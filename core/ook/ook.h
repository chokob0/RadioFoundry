// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// OOK remote control codes (docs/spec/ook.md): the fixed-code encoders of the common 433 MHz remotes and the memories
// that hold them. A code becomes chips of te_us each, 1 the carrier on, one frame of bits then its sync; the radio core
// repeats the frame while PTT is held, OOK_TX_MAX_MS at most (radio_sm.c)
#ifndef RFOUNDRY_OOK_H
#define RFOUNDRY_OOK_H

#include <stdbool.h>
#include <stdint.h>

#define OOK_MEMS		16u	// stored memories
#define OOK_NAME_LEN		8u	// a memory's name, without the terminator
#define OOK_BITS_MAX		32u	// a binary code's longest
#define OOK_TRITS		12u	// a PT2262 code: 12 trits (address and data), 0 1 or F
#define OOK_CHIPS_MAX		160u	// the longest frame: 32 bits x 4 chips + the sync's 32
#define OOK_TE_MIN_US		100u
#define OOK_TE_MAX_US		2000u
#define OOK_TE_DEFAULT_US	350u
#define OOK_TX_MAX_MS		10000u	// one send's longest: PTT held past it stops sending until released

typedef enum {
	OOK_EV1527,		// 24 bits (20 address + 4 data): 1 = 3 chips on 1 off, 0 = 1 on 3 off; sync 1 on 31 off
	OOK_PT2262,		// 12 trits: 0 = 1000 1000, 1 = 1110 1110, F (open) = 1000 1110; sync 1 on 31 off
	OOK_BINARY,		// 1 to 32 bits, chipped as EV1527's; the same sync
	OOK_PROTOS
} ook_proto_t;

#define OOK_TRIT_0	0u
#define OOK_TRIT_1	1u
#define OOK_TRIT_F	2u

typedef struct {
	char name[OOK_NAME_LEN + 1];
	uint32_t hz;		// the carrier
	uint8_t proto;		// ook_proto_t
	uint8_t nbits;		// OOK_BINARY: 1..32; EV1527 24, PT2262 12 (trits)
	uint16_t te_us;		// one chip
	uint32_t code;		// the bits, the first sent highest (bit nbits-1); PT2262: two bits a trit, the first highest
} ook_mem_t;

// The carriers fixed-code remotes use (their SAW resonators' frequencies): an OOK memory is on one of these, those
// the radio can transmit on (ui_ook.c). 433.930: remotes at the top of 433.92's tolerance, as many measure
#define OOK_FREQS	4u
extern const uint32_t ook_freqs[OOK_FREQS];
#define OOK_DEFAULT_HZ	433920000u

// A new memory: EV1527, code 0, OOK_TE_DEFAULT_US, on hz
void ook_mem_default(ook_mem_t *m, uint32_t hz);
// Puts its fields in range (nbits for the protocol, te_us, the code's unused bits clear). False: hz 0
bool ook_mem_valid(ook_mem_t *m);
// The code's symbols: bits, or trits for PT2262
uint8_t ook_symbols(const ook_mem_t *m);
// Symbol i (0 the first sent): 0, 1 or OOK_TRIT_F
uint8_t ook_symbol(const ook_mem_t *m, uint8_t i);
void ook_set_symbol(ook_mem_t *m, uint8_t i, uint8_t v);
// The frame's chips, MSB first into out (OOK_CHIPS_MAX / 8 bytes): their count, 0 for an invalid memory
uint16_t ook_chips(const ook_mem_t *m, uint8_t out[OOK_CHIPS_MAX / 8]);
// A frame's length in microseconds
uint32_t ook_frame_us(const ook_mem_t *m);

// The stored record (a codeplug key, CODEPLUG_KEY_OOK + slot): version u8, proto u8, nbits u8, te_us u16, hz u32,
// code u32, name (up to OOK_NAME_LEN bytes, no terminator), little-endian; grown by appending
#define OOK_REC_VERSION	1u
#define OOK_REC_HEAD	15u
#define OOK_REC_MAX	(OOK_REC_HEAD + OOK_NAME_LEN)
uint8_t ook_rec_encode(const ook_mem_t *m, uint8_t out[OOK_REC_MAX]);
bool ook_rec_decode(const uint8_t *b, int len, ook_mem_t *m);

#endif
