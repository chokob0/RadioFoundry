// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// POCSAG paging (ITU-R M.584-2): codewords, the batch structure, numeric and alphanumeric messages. No I/O: the
// encoder lays a transmission out as 32-bit words, the decoder takes the batches a receiver framed after each sync.
#ifndef RFOUNDRY_POCSAG_H
#define RFOUNDRY_POCSAG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define POCSAG_SYNC		0x7CD215D8u
#define POCSAG_IDLE		0x7A89C197u
#define POCSAG_PREAMBLE_BITS	576u		// at least: 1010... (M.584 annex 1, 4.1)
#define POCSAG_BATCH_WORDS	16u		// 8 frames of 2 codewords after each sync
#define POCSAG_RIC_MAX		0x1FFFFFu	// 21 bits
#define POCSAG_TEXT_MAX		80u

// What a message's bits are read as. The function bits pick it by the usual convention: 0 numeric, 3 alphanumeric;
// 1 and 2 are tone-only alerts unless message words follow, which are then read as alphanumeric
enum { POCSAG_TONE, POCSAG_NUMERIC, POCSAG_ALPHA };

typedef struct {
	uint32_t ric;		// 21-bit address
	uint8_t fn_bits;	// the function bits, 0..3
	uint8_t type;		// POCSAG_*
	bool errors;		// a message codeword could not be corrected: the text has gaps ('?' for alpha)
	uint8_t len;
	char text[POCSAG_TEXT_MAX + 1];
} pocsag_page_t;

// ── Codewords: BCH(31,21) plus even parity ──
uint32_t pocsag_cw(uint32_t data21);	// 21 information bits (flag first) to a codeword
// Corrects up to two bit errors. Returns the bits fixed (0..2), or -1: not a codeword
int pocsag_cw_fix(uint32_t *cw);
uint32_t pocsag_cw_address(uint32_t ric, uint8_t func);	// the address codeword (frame: ric & 7)
// Message codewords of a page's text (numeric or alpha by type). Returns how many (at most max)
unsigned pocsag_cw_message(const pocsag_page_t *p, uint32_t *out, unsigned max);

// ── A transmission: sync + 16 words per batch, after the preamble. Returns the words written, 0 when they don't fit
// (max is a multiple of 17 at most needed) ──
size_t pocsag_encode(const pocsag_page_t *pages, unsigned n, uint32_t *words, size_t max);

// ── Receive: the batches behind each sync, in order. A page reaches the callback when the next address or idle word,
// or pocsag_rx_end, closes it ──
typedef void (*pocsag_page_cb_t)(const pocsag_page_t *p, void *ctx);
typedef struct {
	pocsag_page_cb_t cb;
	void *ctx;
	bool open;		// a page is being collected
	pocsag_page_t page;
	uint32_t bits;		// message bits not yet a character
	uint8_t nbits;
	uint8_t nmsg;		// message codewords of the page
	uint32_t pages, fixed, bad;	// counts: pages, codewords corrected, codewords lost
} pocsag_rx_t;
void pocsag_rx_init(pocsag_rx_t *r, pocsag_page_cb_t cb, void *ctx);
void pocsag_rx_batch(pocsag_rx_t *r, const uint32_t words[POCSAG_BATCH_WORDS]);
void pocsag_rx_end(pocsag_rx_t *r);	// the signal is gone: a page in hand is delivered

#endif
