// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// D-STAR through the air: one engine (lyra's dv_engine) transmits a call on a fake provider; its symbols are modulated
// (GMSK BT 0.5 as a D-STAR radio sends, or the RRC pulse a DMR modem chip puts on them), go through an FM tap at
// 8 kHz with noise, the soft modem, and a second engine's receiver. The header, the voice frames and the end must
// come out. Channel model as pocsagTest's
#include "dstar/dv_engine.h"
#include "air/air_softmodem.h"
#include "air/air_syms.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static uint32_t seed = 12345;
static uint32_t rng(void)
{
	seed = seed * 1103515245u + 12345u;
	return seed >> 1;
}

#define FRAMES	60	// voice frames sent: more than two superframes

// ── The fake providers: 0 transmits (chunks collected), 1 receives (the soft modem's chunks) ──
static air_event_cb_t pcb[2];
static void *pctx[2];
static uint8_t txsyms[20000 / 4];
static uint32_t ntx;
static bool tx_last;
static uint8_t qn;
static uint32_t f_fit(const air_profile_t *p) { (void)p; return AIR_FIT_RX | AIR_FIT_TX | AIR_FIT_SOFT; }
static bool f_open0(const air_profile_t *p, air_event_cb_t cb, void *ctx) { (void)p; pcb[0] = cb; pctx[0] = ctx; return true; }
static bool f_open1(const air_profile_t *p, air_event_cb_t cb, void *ctx) { (void)p; pcb[1] = cb; pctx[1] = ctx; return true; }
static void f_close0(void) { pcb[0] = NULL; }
static void f_close1(void) { pcb[1] = NULL; }
static void f_restart(void) { }
static bool f_begin(void) { return true; }
static bool f_queue(const air_tx_chunk_t *c)
{
	if (qn == 4)
		return false;
	qn++;
	for (uint16_t i = 0; i < c->nsyms && ntx < sizeof txsyms * 4; i++)
		air_sym_put(txsyms + ntx / 4, (uint16_t)(ntx % 4), air_sym_get(c->syms, i)), ntx++;
	if (c->flags & AIR_TX_LAST)
		tx_last = true;
	return true;
}
static uint8_t f_space(void) { return (uint8_t)(4 - qn); }
static void f_end(void) { tx_last = true; }
static void f_abort(void) { }
static uint32_t f_now(void) { return 0; }
static const hal_air_t air0 = { f_fit, f_open0, f_close0, f_restart, f_begin, f_queue, f_space, f_end, f_abort, f_now,
				NULL, NULL, NULL, NULL, 96, 4, 60, 100 };
static const hal_air_t air1 = { f_fit, f_open1, f_close1, f_restart, f_begin, f_queue, f_space, f_end, f_abort, f_now,
				NULL, NULL, NULL, NULL, 96, 4, 60, 100 };

// ── Hooks ──
static const dstar_header_t sent = {
	.my = "EA3XYZ  ", .ur = "CQCQCQ  ", .rpt1 = "EA3XYZ B", .rpt2 = "EA3XYZ G", .suffix = "    ",
	.flags = { DSTAR_FLAG_REPEATER, 0, 0 },
};
static unsigned tx_given, starts, headers_ok, voices, voices_ok, ends;

static bool tx_voice(uint8_t frame[DSTAR_VOICE_BYTES], void *ctx)
{
	(void)ctx;
	if (tx_given >= FRAMES)
		return false;
	for (unsigned i = 0; i < DSTAR_VOICE_BYTES; i++)
		frame[i] = (uint8_t)(tx_given * 7u + i * 31u);
	tx_given++;
	return true;
}

static void rx_start(const dstar_header_t *h, void *ctx)
{
	(void)ctx;
	starts++;
	if (h != NULL && memcmp(h, &sent, sizeof sent) == 0)
		headers_ok++;
}

static void rx_voice(const uint8_t frame[DSTAR_VOICE_BYTES], void *ctx)
{
	(void)ctx;
	bool ok = true;

	for (unsigned i = 0; i < DSTAR_VOICE_BYTES; i++)
		ok = ok && frame[i] == (uint8_t)(voices * 7u + i * 31u);
	voices_ok += ok;
	voices++;
}

static void rx_end(void *ctx)
{
	(void)ctx;
	ends++;
}

// The call through engine 0 into txsyms
static void transmit(void)
{
	static dstar_engine_t e;
	const dstar_engine_hooks_t h = { .tx_voice = tx_voice };
	air_event_t ev = { .kind = AIR_EV_TX_SPACE };

	ntx = 0;
	tx_last = false;
	qn = 0;
	tx_given = 0;
	CHECK(dstar_engine_open(&e, &air0, &h, NULL), "open");
	air_session_tx_preamble(&e.session, DSTAR_IDLE_DIBITS, 120);
	CHECK(dstar_engine_prime(&e, &sent), "prime");
	CHECK(air_session_tx_go(&e.session), "go");
	for (int i = 0; i < 100000 && !tx_last; i++) {
		qn = 0;
		if (tx_given >= FRAMES)
			dstar_engine_stop(&e);
		pcb[0](&ev, pctx[0]);
	}
	CHECK(tx_last, "the transmission ended");
	ev.kind = AIR_EV_TX_DONE;
	pcb[0](&ev, pctx[0]);
	dstar_engine_close(&e);
}

// ── The channel ──
#define FS		240000
#define OSR		(FS / 4800)
#define LEAD		24000
#define LPF_HALF	120
static double wave[(20000 + 100) * OSR + 2 * LEAD];
static uint32_t wave_n;
static int16_t tap[sizeof wave / sizeof wave[0] / 30 + 1];
static uint32_t tap_n;

static double gauss(void)
{
	double u = (rng() % 1000000 + 1) / 1000001.0, w = (rng() % 1000000) / 1000000.0;

	return sqrt(-2 * log(u)) * cos(2 * M_PI * w);
}

// gmsk: NRZ through a Gaussian filter BT 0.5 (D-STAR); else RRC 0.2 (a DMR modem chip's pulse)
static void modulate(bool gmsk, double dev_outer)
{
	static double h[8 * OSR + 1];
	int half = 4 * OSR, n = 2 * half + 1;
	double sum = 0;

	for (int i = 0; i < n; i++) {
		double x = (double)(i - half) / OSR, v;

		if (gmsk) {
			double sigma = sqrt(log(2.0)) / (2 * M_PI * 0.5);	// symbol periods

			v = 0;
			for (int k = -OSR / 2; k < OSR / 2; k++) {	// the Gaussian over one symbol's rectangle
				double t = x - (double)k / OSR;
				v += exp(-t * t / (2 * sigma * sigma));
			}
		} else {
			double a = 0.2;

			if (fabs(x) < 1e-9)
				v = 1 - a + 4 * a / M_PI;
			else if (fabs(fabs(4 * a * x) - 1) < 1e-6)
				v = a / sqrt(2) * ((1 + 2 / M_PI) * sin(M_PI / (4 * a)) + (1 - 2 / M_PI) * cos(M_PI / (4 * a)));
			else
				v = (sin(M_PI * x * (1 - a)) + 4 * a * x * cos(M_PI * x * (1 + a))) /
				    (M_PI * x * (1 - (4 * a * x) * (4 * a * x)));
		}
		h[i] = v;
		sum += v;
	}
	for (int i = 0; i < n; i++)
		h[i] *= OSR / sum;
	wave_n = LEAD + ntx * OSR + LEAD;
	memset(wave, 0, wave_n * sizeof(double));
	for (uint32_t k = 0; k < ntx; k++) {
		long at = LEAD + (long)k * OSR - half;
		double lv = air_sym_level(air_sym_get(txsyms + k / 4, (uint16_t)(k % 4))) * (dev_outer / 3.0);

		for (int i = 0; i < n; i++)
			if (at + i >= 0 && at + i < (long)wave_n)
				wave[at + i] += lv * h[i];
	}
}

static void sample_tap(double hi_hz, double counts_per_khz, double off, double sigma)
{
	static double lpf[2 * LPF_HALF + 1];
	double sum = 0;

	for (int i = -LPF_HALF; i <= LPF_HALF; i++) {
		double x = 2 * M_PI * hi_hz / FS * i, w = 0.54 + 0.46 * cos(M_PI * i / LPF_HALF);

		lpf[i + LPF_HALF] = (i ? sin(x) / x : 1) * w;
		sum += lpf[i + LPF_HALF];
	}
	tap_n = 0;
	for (uint32_t j = 7 + LPF_HALF; j + LPF_HALF < wave_n; j += FS / 8000) {
		double v = 0;

		for (int i = -LPF_HALF; i <= LPF_HALF; i++)
			v += wave[j + (uint32_t)i] * lpf[i + LPF_HALF];
		v = v / sum / 1000 * counts_per_khz + off + sigma * gauss();
		tap[tap_n++] = (int16_t)lround(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
}

static void out_chunk(const air_chunk_t *c, void *ctx)
{
	air_event_t ev = { .kind = AIR_EV_RX, .chunk = c };

	(void)ctx;
	pcb[1](&ev, pctx[1]);
}

// The tap into engine 1 through the soft modem
static void receive(double sigma)
{
	static dstar_engine_t e;
	static air_softmodem_t m;
	static int16_t all[sizeof tap / sizeof tap[0] + 16000];
	const dstar_engine_hooks_t h = { .rx = { .start = rx_start, .voice = rx_voice, .end = rx_end } };
	uint32_t n = 0;

	starts = headers_ok = voices = voices_ok = ends = 0;
	sample_tap(3400, 2000, 200, sigma);
	for (uint32_t j = 0; j < 8000; j++)	// 1 s without carrier: discriminator noise
		all[n++] = (int16_t)lround(200 + 4000 * gauss());
	for (uint32_t j = 0; j < tap_n; j++)
		all[n++] = tap[j];
	for (uint32_t j = 0; j < 8000; j++)
		all[n++] = (int16_t)lround(200 + 4000 * gauss());
	CHECK(dstar_engine_open(&e, &air1, &h, NULL), "rx open");
	CHECK(air_softmodem_rx_open(&m, &dstar_air_mode.profile, 8000, 0, 0, out_chunk, NULL), "soft modem fits D-STAR");
	for (uint32_t from = 0; from < n; from += 256)
		air_softmodem_rx(&m, all + from, (uint16_t)(n - from < 256 ? n - from : 256), 0x10000000u + from * 125u);
	dstar_engine_close(&e);
}

int main(void)
{
	static const double sigmas[] = { 0, 200, 400, 600, 800, 1000 };

	transmit();
	// Preamble 120 ms, the opening bits, FRAMES frames, the end pattern; one symbol a bit
	CHECK(ntx >= 576 + DSTAR_OPEN_BITS + FRAMES * DSTAR_FRAME_BITS + DSTAR_END_BITS, "%u symbols", ntx);
	CHECK(tx_given == FRAMES, "all voice taken (%u)", tx_given);
	for (int g = 1; g >= 0; g--) {
		modulate(g, 1200);
		printf("  %s at 1.2 kHz, 8 kHz tap (outer level 2400 counts):\n", g ? "GMSK BT 0.5" : "RRC 0.2");
		for (unsigned si = 0; si < sizeof sigmas / sizeof sigmas[0]; si++) {
			receive(sigmas[si]);
			printf("    noise %4.0f: starts %u header %s, voice %u/%u right of %u, ends %u\n", sigmas[si], starts,
			       headers_ok ? "ok" : "--", voices_ok, voices, FRAMES, ends);
			if (sigmas[si] <= 600) {
				CHECK(starts == 1 && headers_ok == 1, "%s noise %.0f: header", g ? "gmsk" : "rrc", sigmas[si]);
				CHECK(voices_ok >= FRAMES - 1 && ends == 1, "%s noise %.0f: voice and end", g ? "gmsk" : "rrc",
				      sigmas[si]);
			}
		}
	}
	if (fails) {
		printf("%d FAILED\n", fails);
		return 1;
	}
	puts("D-STAR engine: a call through GMSK and RRC channels, the soft modem and the receiver");
	return 0;
}
