// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// p25p2gen: a P25 Phase 2 outbound carrier (docs/spec/p25-phase2.md) as its symbols, for a bench transmitter that
// has no Phase 2 job of its own: superframes of both slots, one of them carrying a group call whose voice is a file of
// DMR layout AMBE+2 frames (tests/data/voice/*.ambe), the other idle. Built from the firmware's own encoders.
//
//   p25p2gen OUT.dibits --ambe FILE [--slot 0|1] [--wacn A4C21] [--sysid 2F3] [--nac 293] [--tg 1] [--src 1001]
//            [--lead SF] [--tail SF]
// OUT holds one dibit a byte (0..3, the air interface's packing: 01 +3, 00 +1, 10 -1, 11 -3), 6000 a second.
// lead / tail: idle superframes before and after the call (360 ms each).

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "air/air_syms.h"
#include "fec/rs63.h"
#include "p25/p25.h"
#include "p25/p25p2.h"

enum { P2_IDLE, P2_PTT, P2_V4, P2_V2, P2_ACTIVE, P2_END };

static struct {
	uint64_t seed;
	uint32_t wacn, src;
	uint16_t sysid, nac, tg;
	uint8_t slot;
	uint8_t ess[P25P2_ESS_HEX + P25P2_ESS_PAR];
	uint8_t ess_n;
	const uint8_t *voice;
	size_t voice_n, voice_at;
	uint32_t sf;		// superframe count (ultraframe count = its low 2 bits)
	int call_sf, call_n;	// the call's superframe index (-1 none) and how many it takes
	uint32_t rng;
} g;

static uint8_t rnd(void)
{
	g.rng = g.rng * 1103515245u + 12345u;
	return (uint8_t)(g.rng >> 16);
}

static void ess_make(void)
{
	uint8_t info[12] = { P25_ALGID_CLEAR };	// KID 0, MI 0

	for (int h = 0; h < P25P2_ESS_HEX; h++) {
		g.ess[h] = 0;
		for (int b = 0; b < 6; b++)
			g.ess[h] = (uint8_t)(g.ess[h] << 1 | ((info[(h * 6 + b) / 8] >> (7 - (h * 6 + b) % 8)) & 1));
	}
	fec_rs63_encode(FEC_RS_44_16_29, g.ess);
}

static void pdu_make(uint8_t *pdu, uint8_t type)
{
	memset(pdu, 0, P25P2_PDU_BYTES);
	if (type == P2_PTT) {
		pdu[0] = P25P2_MAC_PTT << 5 | 1 << 2;
		pdu[10] = P25_ALGID_CLEAR;
		pdu[13] = (uint8_t)(g.src >> 16);
		pdu[14] = (uint8_t)(g.src >> 8);
		pdu[15] = (uint8_t)g.src;
		pdu[16] = (uint8_t)(g.tg >> 8);
		pdu[17] = (uint8_t)g.tg;
	} else if (type == P2_ACTIVE) {
		pdu[0] = P25P2_MAC_ACTIVE << 5;
		pdu[1] = P25P2_MSG_GRP_VCU;
		pdu[3] = (uint8_t)(g.tg >> 8);
		pdu[4] = (uint8_t)g.tg;
		pdu[5] = (uint8_t)(g.src >> 16);
		pdu[6] = (uint8_t)(g.src >> 8);
		pdu[7] = (uint8_t)g.src;
	} else if (type == P2_END) {
		pdu[0] = P25P2_MAC_END_PTT << 5 | P25P2_OFFSET_NONE << 2;
		pdu[2] = (uint8_t)(g.nac >> 8);
		pdu[3] = (uint8_t)g.nac;
		memset(pdu + 13, 0xFF, 3);
		pdu[16] = (uint8_t)(g.tg >> 8);
		pdu[17] = (uint8_t)g.tg;
	} else {
		pdu[0] = P25P2_MAC_IDLE << 5 | P25P2_OFFSET_NONE << 2;
	}
}

static void voice_frame(uint8_t frame[P25P2_VOICE_BYTES])
{
	size_t n = g.voice_n / 9;

	memcpy(frame, g.voice + 9 * (g.voice_at < n ? g.voice_at : n - 1), 9);	// the last one repeats
	g.voice_at++;
}

// The burst at place pos of superframe g.sf, then the ISCH halves at both ends (as radioCoreTest's p2_burst)
static void burst(uint8_t *b, uint8_t pos)
{
	static const uint8_t first[6] = { P2_PTT, P2_PTT, P2_V4, P2_V4, P2_V4, P2_ACTIVE };
	static const uint8_t voice[6] = { P2_V4, P2_V4, P2_V4, P2_V2, P2_V4, P2_ACTIVE };
	static const uint8_t last[6] = { P2_V4, P2_V4, P2_V2, P2_END, P2_END, P2_IDLE };
	uint8_t type = P2_IDLE;
	bool sacch = pos >= 10;

	for (int i = 0; i < P25P2_BURST_BYTES; i++)
		b[i] = rnd();
	if (p25p2_lch_of(pos) == g.slot && g.call_sf >= 0 && g.call_sf < g.call_n) {
		uint8_t n = sacch ? 5 : (uint8_t)(pos / 2);

		type = g.call_sf == 0 ? first[n] : g.call_sf < g.call_n - 1 ? voice[n] : last[n];
	}
	if (type == P2_V4 || type == P2_V2) {
		for (uint8_t n = 0; n < (type == P2_V4 ? 4 : 2); n++) {
			uint8_t frame[P25P2_VOICE_BYTES];

			voice_frame(frame);
			p25p2_voice_put(b, n, frame);
		}
		if (type == P2_V4) {
			p25p2_ess_b_put(b, g.ess + P25P2_ESS_B_HEX * (g.ess_n & 3));
			g.ess_n++;
		} else {
			p25p2_ess_a_put(b, g.ess + P25P2_ESS_HEX);
			g.ess_n = 0;
		}
		p25p2_scramble(b, g.seed, pos, false);
		p25p2_duid_put(b, type == P2_V4 ? P25P2_DUID_4V : P25P2_DUID_2V);
	} else {
		uint8_t pdu[P25P2_PDU_BYTES];
		bool scramble = type != P2_IDLE && type != P2_END;

		pdu_make(pdu, type);
		p25p2_pdu_crc_set(pdu, !sacch);
		p25p2_oemi_encode(b, !sacch, pdu);
		if (!sacch)
			for (uint16_t i = 0; i < 21; i++)
				air_sym_put(b, (uint16_t)(79 + i), (uint8_t)(P25P2_S_OEMI_SYNC >> (40 - 2 * i)));
		if (scramble)
			p25p2_scramble(b, g.seed, pos, !sacch);
		p25p2_duid_put(b, sacch ? (scramble ? P25P2_DUID_SACCH_S : P25P2_DUID_SACCH) :
					 (scramble ? P25P2_DUID_FACCH_S : P25P2_DUID_FACCH));
	}
	for (int k = 0; k < 2; k++) {
		uint8_t at = (uint8_t)((pos + k) % P25P2_SF_BURSTS);
		uint32_t sf = g.sf + (pos + k) / P25P2_SF_BURSTS;
		uint64_t w = P25P2_S_ISCH;

		if (at == 0 || at == 1 || at == 4 || at == 5 || at == 8 || at == 9)
			w = p25p2_isch_encode((uint16_t)((at & 3) << 5 | (at / 4) << 3 | (sf & 3)));
		for (int i = 0; i < 10; i++) {
			if (k == 0)
				air_sym_put(b, (uint16_t)i, (uint8_t)(w >> (18 - 2 * i)));
			else
				air_sym_put(b, (uint16_t)(170 + i), (uint8_t)(w >> (38 - 2 * i)));
		}
	}
}

static const char *opt(int argc, char **argv, const char *name, const char *def)
{
	for (int i = 2; i + 1 < argc; i++)
		if (!strcmp(argv[i], name))
			return argv[i + 1];
	return def;
}

int main(int argc, char **argv)
{
	FILE *f, *o;
	long len;
	int lead, tail;
	uint8_t b[P25P2_BURST_BYTES];
	size_t syms = 0;

	if (argc < 2 || !opt(argc, argv, "--ambe", NULL)) {
		fprintf(stderr, "usage: p25p2gen OUT.dibits --ambe FILE [--slot N] [--wacn H] [--sysid H] [--nac H] "
				"[--tg N] [--src N] [--lead SF] [--tail SF]\n");
		return 2;
	}
	f = fopen(opt(argc, argv, "--ambe", NULL), "rb");
	if (!f || fseek(f, 0, SEEK_END) || (len = ftell(f)) < 9) {
		fprintf(stderr, "p25p2gen: can't read the voice file\n");
		return 1;
	}
	rewind(f);
	g.voice = malloc((size_t)len);
	if (fread((void *)g.voice, 1, (size_t)len, f) != (size_t)len)
		return 1;
	fclose(f);
	g.voice_n = (size_t)len;
	g.wacn = (uint32_t)strtoul(opt(argc, argv, "--wacn", "A4C21"), NULL, 16);
	g.sysid = (uint16_t)strtoul(opt(argc, argv, "--sysid", "2F3"), NULL, 16);
	g.nac = (uint16_t)strtoul(opt(argc, argv, "--nac", "293"), NULL, 16);
	g.tg = (uint16_t)atoi(opt(argc, argv, "--tg", "1"));
	g.src = (uint32_t)atol(opt(argc, argv, "--src", "1001"));
	g.slot = (uint8_t)(atoi(opt(argc, argv, "--slot", "0")) & 1);
	lead = atoi(opt(argc, argv, "--lead", "3"));
	tail = atoi(opt(argc, argv, "--tail", "3"));
	g.seed = p25p2_seed(g.wacn, g.sysid, g.nac);
	g.rng = 0x2F2F2F;
	ess_make();
	// frames: 12 in the first superframe, 18 in each middle one, 10 in the last
	{
		long frames = (long)(g.voice_n / 9), n = 2;

		while (12 + 18 * (n - 2) + 10 < frames)
			n++;
		g.call_n = (int)n;
	}
	o = fopen(argv[1], "wb");
	if (!o)
		return 1;
	for (int s = 0; s < lead + g.call_n + tail; s++, g.sf++) {
		g.call_sf = s - lead;
		if (g.call_sf >= g.call_n)
			g.call_sf = -1;
		for (uint8_t pos = 0; pos < P25P2_SF_BURSTS; pos++) {
			burst(b, pos);
			for (uint16_t i = 0; i < P25P2_BURST_SYMS; i++)
				fputc(air_sym_get(b, i), o);
			syms += P25P2_BURST_SYMS;
		}
	}
	fclose(o);
	printf("{\"ev\":\"p25p2gen\",\"syms\":%zu,\"call_sf\":%d,\"lead_sf\":%d,\"frames\":%zu,\"slot\":%u}\n", syms,
	       g.call_n, lead, g.voice_n / 9, g.slot);
	return 0;
}
