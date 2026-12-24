// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// dPMR Mode 1 transmit framing (ETSI TS 102 658 V2.6.1): preamble, Communications_Start header, voice superframes and
// the End frame, as bits ready for the 4FSK modulator (two bits per symbol, MSB first). The vocoder's 72-bit TCH frames
// (AMBE+2 with FEC, 20 ms each) go in unchanged.
#ifndef DPMR_FRAME_H
#define DPMR_FRAME_H

#include <stdbool.h>
#include <stdint.h>
#include "config.h"
#if CONFIG_DPMR_AES
#include "dpmr_aes.h"
#include "dmr/dmrAes.h"
#endif

#define DPMR_PREAMBLE_BITS	72u
#define DPMR_HEADER_BITS	312u	// FS1 48 + MI0 120 + CC 24 + MI1 120 (after the preamble)
#define DPMR_FRAME_BITS		384u	// one 80 ms payload frame: FS2 or CC 24 + CCH 72 + 4 x TCH 72
#define DPMR_END_BITS		96u	// FS3 24 + END0 36 + END1 36 (clause 7.7: one 36-bit block, repeated)
#define DPMR_TCH_BYTES		9u
#define DPMR_VERSION_MFR	3u	// V: manufacturer specific TCH content (table 5.111)
#define DPMR_ID_ALL		0xF833A6u	// "*******": All Talkgroup ID10, every MS whatever its prefix (table A.4)

typedef struct {
	uint32_t called;	// 24-bit air interface ID: an individual MS or a talkgroup (dpmr_id_from_dial)
	uint32_t calling;	// our own ID
	uint8_t cc;		// channel code 0..63 (table 6.1; dpmr_cc_from_hz when none is programmed)
	bool emergency;
	bool all_call;		// comms format 00 (all call) instead of 01 (peer to peer)
} dpmr_tx_cfg_t;

// "1234567" or a talkgroup "468956*" (B2 algorithm, table A.1); "*******" is the all call. 0 when not a valid string
uint32_t dpmr_id_from_dial(const char *s);
// Mode 1 and 2 channel code from the channel centre frequency (clause 6.1.5.1). raster_6k25: a 6,25 kHz raster
uint8_t dpmr_cc_from_hz(uint32_t hz, bool raster_6k25);

// Each writes MSB first into out (zeroed by the caller is not needed) and returns the number of bits
unsigned dpmr_preamble(uint8_t *out, unsigned bits);			// bits: a multiple of 8, at least 72
unsigned dpmr_header(uint8_t out[DPMR_HEADER_BITS / 8], const dpmr_tx_cfg_t *cfg);
// fn 0..3 within the superframe; tch: four 9-byte vocoder frames
unsigned dpmr_payload(uint8_t out[DPMR_FRAME_BITS / 8], const dpmr_tx_cfg_t *cfg, unsigned fn,
		      const uint8_t tch[4][DPMR_TCH_BYTES]);
unsigned dpmr_end(uint8_t out[DPMR_END_BITS / 8]);

// Shared with the receiver: the CCH of a payload frame, bits 24..95 of the frame. Returns false when a Hamming word
// can't be corrected or the CRC fails; fills fn and the 41 CCH bits' fields
typedef struct {
	uint8_t fn;
	uint16_t id12;
	uint8_t mode, version, format;
	bool emergency;
	uint32_t sld;
} dpmr_cch_t;
bool dpmr_cch_decode(const uint8_t air[9], dpmr_cch_t *out);
// The header's MI (120 bits): Communications_Start fields
typedef struct {
	uint8_t mt;
	uint32_t called, calling;
	uint8_t mode, version, format;
	bool emergency;
	uint8_t mi_type, mi_det;
} dpmr_mi_t;
bool dpmr_mi_decode(const uint8_t air[15], dpmr_mi_t *out);

// ── A transmitted call, built one block at a time for the modulator (the nxdn_call_tx_t contract): preamble and
// header (192 symbols), payload frames (192 each, four to a superframe), the End frame (48). Symbols are dibits, four
// per byte, MSB first.
#define DPMR_BLOCK_SYMS		192u
typedef struct {
	dpmr_tx_cfg_t cfg;
	uint8_t state;
	bool ending;
	uint8_t fn;		// payload frame of the superframe, 0..3
	uint8_t nvoice;		// TCH filled in the frame in hand
	uint8_t silence[DPMR_TCH_BYTES];	// what completes an ended superframe
	uint16_t nsyms, ready, sent;
	uint8_t block[DPMR_BLOCK_SYMS / 4];
#if CONFIG_DPMR_AES
	const aes256_ctx_t *key;	// NULL: a clear call
	dmrAesSeq_t *seq;		// the radio's MI sequence: superframes are used up as they start
	dpmr_pi_t pi;			// of the superframe in hand; the first one's until it starts
	uint32_t first_mi, sf;		// superframes started
	uint8_t ks[DPMR_AES_FRAME_KS];
	uint8_t quiet[DPMR_TCH_BYTES];	// goes for a voice frame that can't be encrypted
#endif
} dpmr_tx_t;
void dpmr_tx_begin(dpmr_tx_t *t, const dpmr_tx_cfg_t *cfg);
#if CONFIG_DPMR_AES
// An AES-256 call (docs/spec/dpmr.md 5) from the over seq holds (its tx_mi): a second header with the algorithm, key ID
// and MI, then encrypted superframes. key, seq: the caller's until the call is done. The call ends by itself where the
// saved reservation does. False, and no symbols: no key or no MI
bool dpmr_tx_begin_aes(dpmr_tx_t *t, const dpmr_tx_cfg_t *cfg, const aes256_ctx_t *key, uint8_t key_id, dmrAesSeq_t *seq,
		       const uint8_t silence[DPMR_TCH_BYTES]);
#endif
uint16_t dpmr_tx_ready(const dpmr_tx_t *t, uint16_t *first);	// symbols from `first` that can go now
const uint8_t *dpmr_tx_syms(const dpmr_tx_t *t);
void dpmr_tx_sent(dpmr_tx_t *t, uint16_t n);
bool dpmr_tx_wants_voice(const dpmr_tx_t *t);
bool dpmr_tx_voice(dpmr_tx_t *t, const uint8_t tch[DPMR_TCH_BYTES]);	// false: no TCH wanted now
// The operator let go: the superframe in hand is completed with silence (clause 11.1), then the End frame. A
// superframe with nothing on air yet is not sent
void dpmr_tx_end(dpmr_tx_t *t, const uint8_t silence[DPMR_TCH_BYTES]);
bool dpmr_tx_done(const dpmr_tx_t *t);

#endif
