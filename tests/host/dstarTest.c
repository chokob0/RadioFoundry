// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// D-STAR end to end without the air: a transmission's bits as the engine puts them on air (lyra's dv_stream and
// dv_frame), voice from the 2400 bit/s MBE encoder, into the receiver; the header, every voice frame and the end come
// out, and the decoded voice carries the tone
#include "dstar/dv_stream.h"
#include "mbe/mbe2400.h"
#include "mbe/mbe_est.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define FRAMES	50	// one second

static const dstar_header_t sent = {
	.my = "EA3XYZ  ", .ur = "CQCQCQ  ", .rpt1 = "DIRECT  ", .rpt2 = "DIRECT  ", .suffix = "    ",
};
static unsigned starts, ends, voices;
static uint8_t got[FRAMES + 4][DSTAR_VOICE_BYTES];
static char message_got[DSTAR_MESSAGE_CHARS + 1];

static void start(const dstar_header_t *h, void *ctx)
{
	(void)ctx;
	assert(h != NULL && memcmp(h->my, sent.my, 8) == 0 && memcmp(h->ur, sent.ur, 8) == 0);
	starts++;
}

static void voice(const uint8_t frame[DSTAR_VOICE_BYTES], void *ctx)
{
	(void)ctx;
	if (voices < FRAMES + 4)
		memcpy(got[voices], frame, DSTAR_VOICE_BYTES);
	voices++;
}

static void end(void *ctx)
{
	(void)ctx;
	ends++;
}

static void message(const char text[DSTAR_MESSAGE_CHARS + 1], void *ctx)
{
	(void)ctx;
	memcpy(message_got, text, sizeof message_got);
}

static void bits(dstar_stream_t *r, const uint8_t *b, unsigned n)
{
	for (unsigned i = 0; i < n; i++)
		dstar_stream_bit(r, (b[i / 8] >> (i % 8)) & 1u);
}

// The idle pattern before the header (the engine's preamble, air_session_tx_preamble): 1010...
static void idle(dstar_stream_t *r, unsigned n)
{
	for (unsigned i = 0; i < n; i++)
		dstar_stream_bit(r, (i & 1u) == 0);
}

int main(void)
{
	static mbe2400_state_t st;
	static mbe_est_state_t est;
	static mbe_params_t pr;
	static mbe_state_t ms;
	static mbe_frame_t prev, cur;
	static int32_t buf[MBE_BUF_WORDS];
	const mbe2400_enc_mem_t enc = { .s = &st, .est = &est, .p = &pr, .buf = buf };
	const mbe2400_mem_t dec = { .s = &st, .p = &pr, .mbe = { .s = &ms, .prev = &prev, .cur = &cur, .buf = buf } };
	static uint8_t frames[FRAMES][DSTAR_VOICE_BYTES];
	const dstar_tx_data_t data = { .message = "M17FORGE D-STAR TEST" };
	const dstar_stream_ops_t ops = { .start = start, .voice = voice, .end = end, .message = message };
	dstar_stream_t rx;
	uint8_t open[DSTAR_OPEN_BYTES], raw[DSTAR_HEADER_WITH_FCS];
	int16_t pcm[MBE_FRAME_LEN];

	// A 500 Hz tone, encoded
	mbe2400_enc_init(&enc);
	for (unsigned f = 0; f < FRAMES; f++) {
		for (unsigned i = 0; i < MBE_FRAME_LEN; i++)
			pcm[i] = (int16_t)(8000.0 * sin(2.0 * M_PI * 500.0 * (f * MBE_FRAME_LEN + i) / 8000.0));
		mbe2400_enc_frame(&enc, pcm, frames[f]);
	}

	// On air: preamble, header, the frames with slow data, the end pattern
	dstar_stream_init(&rx, &ops, NULL);
	idle(&rx, 200);
	dstar_open_bits(&sent, open);
	bits(&rx, open, DSTAR_OPEN_BITS);
	assert(starts == 1);
	dstar_header_pack(&sent, raw);
	for (unsigned f = 0; f < FRAMES; f++) {
		uint8_t frame[DSTAR_FRAME_BYTES], slow[DSTAR_SLOW_DATA_BYTES];

		dstar_slow_tx(raw, &data, (uint8_t)(f % DSTAR_SUPERFRAME_FRAMES), (uint8_t)(f / DSTAR_SUPERFRAME_FRAMES), slow);
		dstar_frame_encode(frame, frames[f], slow, (uint8_t)(f % DSTAR_SUPERFRAME_FRAMES));
		bits(&rx, frame, DSTAR_FRAME_BITS);
	}
	bits(&rx, dstar_end, DSTAR_END_BITS);
	idle(&rx, 64);
	printf("starts %u voices %u ends %u message \"%s\"\n", starts, voices, ends, message_got);
	assert(starts == 1 && ends == 1);
	assert(voices == FRAMES);
	assert(memcmp(got, frames, sizeof frames) == 0);
	assert(strcmp(message_got, "M17FORGE D-STAR TEST") == 0);

	// The frames received decode to the tone: most of the energy near 500 Hz after the decoder settles
	mbe2400_dec_init(&dec);
	double e = 0, tone = 0;
	for (unsigned f = 0; f < FRAMES; f++) {
		uint8_t errs = 0;
		double c = 0, s = 0;

		assert(mbe2400_dec_frame(&dec, got[f], &errs, pcm) == 0 && errs == 0);
		if (f < 10)
			continue;
		// Frame by frame: the pitch's quantizer puts the tone a few hertz off, which a longer sum would cancel
		for (unsigned i = 0; i < MBE_FRAME_LEN; i++) {
			e += (double)pcm[i] * pcm[i];
			c += pcm[i] * cos(2.0 * M_PI * 500.0 * i / 8000.0);
			s += pcm[i] * sin(2.0 * M_PI * 500.0 * i / 8000.0);
		}
		tone += 2.0 * (c * c + s * s) / MBE_FRAME_LEN;
	}
	double n = (FRAMES - 10) * MBE_FRAME_LEN;
	printf("decoded RMS %.0f, at 500 Hz %.0f%%\n", sqrt(e / n), 100.0 * tone / e);
	fflush(stdout);
	assert(sqrt(e / n) > 500.0 && tone > 0.5 * e);
	puts("D-STAR: header, voice frames, slow-data message and end through the receiver; voice decodes");
	return 0;
}
