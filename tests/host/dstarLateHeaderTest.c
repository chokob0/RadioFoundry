// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
#include "dstar/dv_stream.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static const dstar_header_t expected = {
	.my = "N0CALL  ", .ur = "CQCQCQ  ", .rpt1 = "DIRECT  ", .rpt2 = "DIRECT  ", .suffix = "TEST",
};
static unsigned starts, late_headers, messages;

static void start(const dstar_header_t *header, void *ctx)
{
	(void)ctx;
	assert(!header);
	starts++;
}

static void late_header(const dstar_header_t *header, void *ctx)
{
	(void)ctx;
	assert(!memcmp(header, &expected, sizeof expected));
	late_headers++;
}

static void message(const char *text, void *ctx)
{
	(void)ctx;
	assert(!strcmp(text, "TEST MESSAGE"));
	messages++;
}

static void send_cycle(dstar_stream_t *receiver, uint8_t *raw, unsigned cycle)
{
	const dstar_tx_data_t data = { .message = "TEST MESSAGE        " };
	const uint8_t voice[DSTAR_VOICE_BYTES] = {0};
	for (unsigned seq = 0; seq < DSTAR_SUPERFRAME_FRAMES; seq++) {
		uint8_t pcm[DSTAR_FRAME_BYTES], slow[DSTAR_SLOW_DATA_BYTES];
		dstar_slow_tx(raw, &data, seq, cycle, slow);
		dstar_frame_encode(pcm, voice, slow, seq);
		for (unsigned bit = 0; bit < DSTAR_FRAME_BITS; bit++)
			dstar_stream_bit(receiver, (pcm[bit / 8u] >> (bit % 8u)) & 1u);
	}
}

int main(void)
{
	const dstar_stream_ops_t ops = { .start = start, .message = message, .late_header = late_header };
	dstar_stream_t receiver;
	uint8_t raw[DSTAR_HEADER_WITH_FCS];
	dstar_stream_init(&receiver, &ops, NULL);
	dstar_header_pack(&expected, raw);
	raw[DSTAR_HEADER_BYTES] ^= 1;
	send_cycle(&receiver, raw, 0); // message before the first repeated header
	assert(!starts && !late_headers && !messages); // late entry requires a second sync
	send_cycle(&receiver, raw, 1); // corrupt repeat
	assert(starts == 1 && !late_headers && !messages);
	raw[DSTAR_HEADER_BYTES] ^= 1;
	send_cycle(&receiver, raw, 1); // next consecutive repeat succeeds
	assert(starts == 1 && late_headers == 1 && !messages);
	send_cycle(&receiver, raw, 1);
	assert(starts == 1 && late_headers == 1 && !messages);
	puts("D-STAR late entry, CRC rejection and all route fields passed");
	return 0;
}
