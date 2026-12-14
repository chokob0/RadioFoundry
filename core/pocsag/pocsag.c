// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// POCSAG paging (pocsag.h). ITU-R M.584-2 annex 1: codeword format (4.2-4.4), BCH(31,21) with generator
// x^10+x^9+x^8+x^6+x^5+x^3+1 plus even parity, batches of a sync and 8 frames, numeric (4-bit) and alphanumeric
// (7-bit ITU-T T.50) messages sent least significant bit first.
#include "pocsag.h"

#include <string.h>

#define BCH_POLY	0x769u		// generator, 11 bits
#define FLAG_MSG	0x80000000u

static const char NUM_CHARS[16] = { '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '*', 'U', ' ', '-', ')', '(' };

static uint32_t parity32(uint32_t v)
{
	v ^= v >> 16;
	v ^= v >> 8;
	v ^= v >> 4;
	v ^= v >> 2;
	v ^= v >> 1;
	return v & 1u;
}

// The remainder of the 31-bit code part (codeword bits 31..1) divided by the generator
static uint16_t syndrome(uint32_t cw)
{
	uint32_t v = cw >> 1;

	for (int i = 30; i >= 10; i--)
		if (v & (1u << i))
			v ^= BCH_POLY << (i - 10);
	return (uint16_t)(v & 0x3FFu);
}

uint32_t pocsag_cw(uint32_t data21)
{
	uint32_t cw = (data21 & 0x1FFFFFu) << 11;

	cw |= (uint32_t)syndrome(cw) << 1;
	return cw | parity32(cw);
}

int pocsag_cw_fix(uint32_t *cw)
{
	uint16_t s = syndrome(*cw), single[31];

	if (s == 0)
		return parity32(*cw) ? (*cw ^= 1u, 1) : 0;	// only the parity bit can be wrong
	for (int i = 0; i < 31; i++)
		single[i] = syndrome(1u << (i + 1));
	for (int i = 0; i < 31; i++) {
		if (single[i] == s) {
			uint32_t v = *cw ^ (1u << (i + 1));
			int n = 1;
			if (parity32(v)) {	// a second error, in the parity bit
				v ^= 1u;
				n = 2;
			}
			*cw = v;
			return n;
		}
	}
	for (int i = 0; i < 31; i++) {
		for (int j = i + 1; j < 31; j++) {
			if ((uint16_t)(single[i] ^ single[j]) == s) {
				uint32_t v = *cw ^ (1u << (i + 1)) ^ (1u << (j + 1));
				if (parity32(v))
					return -1;	// a third error: beyond the code
				*cw = v;
				return 2;
			}
		}
	}
	return -1;
}

uint32_t pocsag_cw_address(uint32_t ric, uint8_t func)
{
	return pocsag_cw(((ric >> 3) & 0x3FFFFu) << 2 | (func & 3u));
}

// Message bits go out first-in-time at bit 30 of each codeword, 20 to a word; characters least significant bit first
typedef struct {
	uint32_t *out;
	unsigned max, n;
	uint32_t acc;
	uint8_t nacc;
} packer_t;

static void pack_bit(packer_t *p, uint32_t b)
{
	p->acc = p->acc << 1 | (b & 1u);
	if (++p->nacc == 20) {
		if (p->n < p->max)
			p->out[p->n] = pocsag_cw(1u << 20 | p->acc);
		p->n++;
		p->acc = 0;
		p->nacc = 0;
	}
}

static void pack_lsb_first(packer_t *p, uint32_t v, unsigned bits)
{
	for (unsigned i = 0; i < bits; i++)
		pack_bit(p, v >> i);
}

static uint8_t num_code(char c)
{
	for (uint8_t i = 0; i < 16; i++)
		if (NUM_CHARS[i] == c)
			return i;
	return 0xC;	// space for anything a numeric pager cannot show
}

unsigned pocsag_cw_message(const pocsag_page_t *p, uint32_t *out, unsigned max)
{
	packer_t k = { .out = out, .max = max };
	unsigned len = p->len <= POCSAG_TEXT_MAX ? p->len : POCSAG_TEXT_MAX;

	if (p->type == POCSAG_TONE)
		return 0;
	for (unsigned i = 0; i < len; i++) {
		if (p->type == POCSAG_NUMERIC)
			pack_lsb_first(&k, num_code(p->text[i]), 4);
		else
			pack_lsb_first(&k, (uint8_t)p->text[i] & 0x7Fu, 7);
	}
	// The last word is filled: spaces for numeric, NUL (EOT for a whole last character) for alphanumeric
	while (k.nacc != 0) {
		if (p->type == POCSAG_NUMERIC)
			pack_lsb_first(&k, 0xC, 4);
		else if (20u - k.nacc >= 7u)
			pack_lsb_first(&k, 0x04, 7);
		else
			pack_bit(&k, 0);
	}
	return k.n <= max ? k.n : max;
}

size_t pocsag_encode(const pocsag_page_t *pages, unsigned n, uint32_t *words, size_t max)
{
	size_t w = 0;		// words written
	unsigned slot = POCSAG_BATCH_WORDS;	// position in the batch in hand; full: a new batch starts

#define PUT(v)	do { if (w >= max) return 0; words[w++] = (v); } while (0)
#define NEXT_SLOT()	do { if (slot == POCSAG_BATCH_WORDS) { PUT(POCSAG_SYNC); slot = 0; } } while (0)
	for (unsigned i = 0; i < n; i++) {
		uint32_t msg[(POCSAG_TEXT_MAX * 7 + 19) / 20];
		unsigned nm = pocsag_cw_message(&pages[i], msg, sizeof msg / sizeof msg[0]);
		unsigned frame = pages[i].ric & 7u;

		// The address goes in its frame: idle up to it, in this batch or the next
		if (slot != POCSAG_BATCH_WORDS && slot > 2u * frame)
			while (slot < POCSAG_BATCH_WORDS) {
				PUT(POCSAG_IDLE);
				slot++;
			}
		NEXT_SLOT();
		while (slot < 2u * frame) {
			PUT(POCSAG_IDLE);
			slot++;
		}
		PUT(pocsag_cw_address(pages[i].ric, pages[i].fn_bits));
		slot++;
		for (unsigned m = 0; m < nm; m++) {
			NEXT_SLOT();
			PUT(msg[m]);
			slot++;
		}
	}
	// An idle word ends the last message; the batch is completed with them
	NEXT_SLOT();
	do {
		PUT(POCSAG_IDLE);
		slot++;
	} while (slot < POCSAG_BATCH_WORDS);
#undef PUT
#undef NEXT_SLOT
	return w;
}

// ── Receive ──
void pocsag_rx_init(pocsag_rx_t *r, pocsag_page_cb_t cb, void *ctx)
{
	memset(r, 0, sizeof *r);
	r->cb = cb;
	r->ctx = ctx;
}

static void add_char(pocsag_rx_t *r, char c)
{
	if (r->page.len < POCSAG_TEXT_MAX)
		r->page.text[r->page.len++] = c;
	r->page.text[r->page.len] = 0;
}

static void close_page(pocsag_rx_t *r)
{
	if (!r->open)
		return;
	r->open = false;
	if (r->page.type != POCSAG_NUMERIC) {
		// Padding at the end: NUL and EOT, and the control characters some senders use
		while (r->page.len && (uint8_t)r->page.text[r->page.len - 1] <= 0x04)
			r->page.text[--r->page.len] = 0;
	} else {
		while (r->page.len && r->page.text[r->page.len - 1] == ' ')
			r->page.text[--r->page.len] = 0;
	}
	r->pages++;
	if (r->cb)
		r->cb(&r->page, r->ctx);
}

static void message_word(pocsag_rx_t *r, uint32_t cw, bool ok)
{
	if (r->nmsg == 0 && r->page.type == POCSAG_TONE)
		r->page.type = POCSAG_ALPHA;	// function 1 or 2 with a message: read it as text
	r->nmsg++;
	for (int b = 30; b >= 11; b--) {
		r->bits |= ((cw >> b) & 1u) << r->nbits;
		r->nbits++;
		if (r->page.type == POCSAG_NUMERIC && r->nbits == 4) {
			add_char(r, ok ? NUM_CHARS[r->bits & 0xFu] : '?');
			r->bits = r->nbits = 0;
		} else if (r->page.type == POCSAG_ALPHA && r->nbits == 7) {
			uint8_t c = (uint8_t)(r->bits & 0x7Fu);
			add_char(r, !ok ? '?' : (c >= 0x20 && c < 0x7F) || c <= 0x04 ? (char)c : c == '\n' || c == '\r' ? ' ' : '.');
			r->bits = r->nbits = 0;
		}
	}
	if (!ok)
		r->page.errors = true;
}

void pocsag_rx_batch(pocsag_rx_t *r, const uint32_t words[POCSAG_BATCH_WORDS])
{
	for (unsigned i = 0; i < POCSAG_BATCH_WORDS; i++) {
		uint32_t cw = words[i];
		int fix = pocsag_cw_fix(&cw);

		if (fix > 0)
			r->fixed++;
		if (fix < 0) {
			r->bad++;
			// A lost word inside a message keeps its place; outside one it is skipped
			if (r->open && r->nmsg)
				message_word(r, cw, false);
			continue;
		}
		if (cw == POCSAG_IDLE) {
			close_page(r);
			continue;
		}
		if (!(cw & FLAG_MSG)) {
			close_page(r);
			memset(&r->page, 0, sizeof r->page);
			r->page.ric = ((cw >> 13) & 0x3FFFFu) << 3 | (i >> 1);
			r->page.fn_bits = (uint8_t)((cw >> 11) & 3u);
			r->page.type = r->page.fn_bits == 0 ? POCSAG_NUMERIC : r->page.fn_bits == 3 ? POCSAG_ALPHA : POCSAG_TONE;
			r->bits = r->nbits = r->nmsg = 0;
			r->open = true;
		} else if (r->open) {
			message_word(r, cw, true);
		}
	}
}

void pocsag_rx_end(pocsag_rx_t *r)
{
	close_page(r);
}
