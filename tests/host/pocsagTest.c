// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// POCSAG (core/pocsag): codewords and their correction, the batch layout against known words, then the engine end
// to end: pages sent through a provider at 4800 symbols/s (each 1200 bit/s bit four symbols, AIR_FIT_RATE_QUAD) and
// the chip's RRC pulse, a modeled discriminator tap at 8 kHz with noise, the soft modem at 1200 symbols/s, the framer
// and the engine's receiver. Both polarities of the tap; 2400 bit/s the same way.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pocsag/pocsag_engine.h"
#include "air/air_syms.h"
#include "air/air_framer.h"
#include "air/air_softmodem.h"

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rng_state = 0xC0FFEE;
static uint32_t rng(void)
{
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 17;
	rng_state ^= rng_state << 5;
	return rng_state;
}

static pocsag_page_t mk(uint32_t ric, uint8_t func, uint8_t type, const char *t)
{
	pocsag_page_t p = { .ric = ric, .fn_bits = func, .type = type };

	p.len = (uint8_t)strlen(t);
	memcpy(p.text, t, p.len);
	return p;
}

#define GOT_MAX	16
static pocsag_page_t got[GOT_MAX];
static unsigned ngot;
static void on_page(const pocsag_page_t *p, void *ctx)
{
	(void)ctx;
	if (ngot < GOT_MAX)
		got[ngot++] = *p;
}

static const pocsag_page_t *pages_ref;
static unsigned npages_ref;
static unsigned pages_matched(void)
{
	unsigned ok = 0;

	for (unsigned i = 0; i < npages_ref; i++)
		for (unsigned k = 0; k < ngot; k++)
			if (got[k].ric == pages_ref[i].ric && got[k].fn_bits == pages_ref[i].fn_bits && !got[k].errors &&
			    strcmp(got[k].text, pages_ref[i].text) == 0) {
				ok++;
				break;
			}
	return ok;
}

static void testCodewords(void)
{
	CHECK(pocsag_cw(POCSAG_IDLE >> 11) == POCSAG_IDLE, "idle is a codeword");
	CHECK(pocsag_cw(POCSAG_SYNC >> 11) == POCSAG_SYNC, "sync is a codeword");
	for (int t = 0; t < 3000; t++) {
		uint32_t cw = pocsag_cw(rng()), e = cw;
		int a = (int)(rng() % 32), b = (int)(rng() % 32), n;

		e ^= 1u << a;
		if (b != a)
			e ^= 1u << b;
		n = pocsag_cw_fix(&e);
		CHECK(n == (a == b ? 1 : 2) && e == cw, "bits %d %d corrected (%d)", a, b, n);
		if (failures)
			return;
	}
	// Three errors are never taken for a codeword with an even parity: they come back as -1 or a different word
	unsigned wrong = 0;
	for (int t = 0; t < 3000; t++) {
		uint32_t cw = pocsag_cw(rng()), e = cw;
		e ^= (1u << 3) | (1u << 17) | (1u << 29);
		if (pocsag_cw_fix(&e) >= 0 && e == cw)
			wrong++;
	}
	CHECK(wrong == 0, "three errors not 'corrected' back");
}

static void testLayout(void)
{
	// Frame 3 for RIC 1234567 (& 7 = 7 -> word 14); a numeric page in one message word
	pocsag_page_t p = mk(1234567, 0, POCSAG_NUMERIC, "12345");
	uint32_t w[34];
	size_t n = pocsag_encode(&p, 1, w, 34);

	CHECK(n == 34, "two batches (%zu words)", n);
	CHECK(w[0] == POCSAG_SYNC && w[17] == POCSAG_SYNC, "syncs");
	for (unsigned i = 1; i < 15; i++)
		CHECK(w[i] == POCSAG_IDLE, "idle before the frame (%u)", i);
	CHECK(w[15] == pocsag_cw_address(1234567, 0), "address in frame 7");
	CHECK((w[16] & 0x80000000u) && w[18] == POCSAG_IDLE, "message word, then idle in the next batch");
	// The address codeword's bits: flag 0, 18 address bits, 2 function bits
	CHECK((pocsag_cw_address(1234567, 3) >> 11) == ((1234567u >> 3) << 2 | 3u), "address bits");
	// Too little room: 0
	CHECK(pocsag_encode(&p, 1, w, 20) == 0, "no room");
}

// ── The fake provider: TX chunks collected, everything instantly on air ──
static air_event_cb_t pcb;
static void *pctx;
static uint8_t txsyms[200000 / 4];
static uint32_t ntx;
static bool tx_last, tx_on;
static uint8_t qn;	// chunks queued, not yet on air
static uint32_t fit_bits;
static uint32_t f_fit(const air_profile_t *p) { (void)p; return fit_bits; }
static bool f_open(const air_profile_t *p, air_event_cb_t cb, void *ctx) { (void)p; pcb = cb; pctx = ctx; return true; }
static void f_close(void) { pcb = NULL; }
static void f_restart(void) { }
static bool f_begin(void) { tx_on = true; return true; }
static bool f_queue(const air_tx_chunk_t *c)
{
	if (qn == 4)
		return false;
	qn++;
	for (uint16_t i = 0; i < c->nsyms; i++)
		air_sym_put(txsyms + ntx / 4, (uint16_t)(ntx % 4), air_sym_get(c->syms, i)), ntx++;
	if (c->flags & AIR_TX_LAST)
		tx_last = true;
	return true;
}
static uint8_t f_space(void) { return (uint8_t)(4 - qn); }
static void f_end(void) { tx_last = true; }
static void f_abort(void) { tx_on = false; }
static uint32_t f_now(void) { return 0; }
static hal_air_t fair = { f_fit, f_open, f_close, f_restart, f_begin, f_queue, f_space, f_end, f_abort, f_now,
			  NULL, NULL, NULL, NULL, 144, 4, 60, 100 };

// Sends pages through the engine, returns the 4800 symbols/s stream in txsyms
static bool send(uint16_t baud, const pocsag_page_t *p, unsigned n)
{
	static pocsag_engine_t e;
	pocsag_engine_hooks_t h = { 0 };
	air_event_t ev = { .kind = AIR_EV_TX_SPACE };

	memset(txsyms, 0, sizeof txsyms);
	ntx = 0;
	tx_last = tx_on = false;
	qn = 0;
	fit_bits = AIR_FIT_RX | AIR_FIT_TX | (baud == 1200 ? AIR_FIT_RATE_QUAD : AIR_FIT_RATE_DOUBLED);
	if (!pocsag_engine_begin(&e, &fair, baud, &h, NULL))
		return false;
	if (!pocsag_engine_tx_prepare(&e, p, n) || !pocsag_engine_tx_go(&e))
		return false;
	for (int i = 0; i < 100000 && !tx_last; i++) {
		qn = 0;		// the queue went on air
		pcb(&ev, pctx);
	}
	ev.kind = AIR_EV_TX_DONE;
	pcb(&ev, pctx);
	CHECK(pocsag_engine_tx_state(&e) == AIR_TX_DONE, "done");
	pocsag_engine_tx_clear(&e);
	CHECK(!pocsag_engine_tx_prepare(&e, p, 0), "nothing to send");
	pocsag_engine_end(&e);
	return tx_last;
}

// ── The channel model (as nxdnEngineTest's): RRC 0.2 at 4800 symbols/s, outer level at 4.5 kHz, a tap at 8 kHz ──
#define FS		240000
#define SPAN		8
#define LEAD		24000
#define LPF_HALF	120
static double wave[200000 * 50 + 2 * LEAD];
static uint32_t wave_n;
static int16_t tap[sizeof wave / sizeof wave[0] / 30 + 1];
static uint32_t tap_n;

static double gauss(void)
{
	double u = (rng() % 1000000 + 1) / 1000001.0, w = (rng() % 1000000) / 1000000.0;

	return sqrt(-2 * log(u)) * cos(2 * M_PI * w);
}

static void modulate(uint32_t rate, double dev_outer)
{
	static double h[2 * SPAN * 50 + 1];
	int osr = (int)(FS / rate), n = 2 * SPAN * osr + 1;
	double a = 0.2, sum = 0;

	for (int i = 0; i < n; i++) {
		double x = (double)(i - SPAN * osr) / osr, v;

		if (fabs(x) < 1e-9)
			v = 1 - a + 4 * a / M_PI;
		else if (fabs(fabs(4 * a * x) - 1) < 1e-6)
			v = a / sqrt(2) * ((1 + 2 / M_PI) * sin(M_PI / (4 * a)) + (1 - 2 / M_PI) * cos(M_PI / (4 * a)));
		else
			v = (sin(M_PI * x * (1 - a)) + 4 * a * x * cos(M_PI * x * (1 + a))) / (M_PI * x * (1 - (4 * a * x) * (4 * a * x)));
		h[i] = v;
		sum += v;
	}
	for (int i = 0; i < n; i++)
		h[i] *= osr / sum;
	wave_n = LEAD + ntx * (uint32_t)osr + LEAD;
	memset(wave, 0, wave_n * sizeof(double));
	for (uint32_t k = 0; k < ntx; k++) {
		long at = LEAD + (long)k * osr - SPAN * osr;
		double lv = air_sym_level(air_sym_get(txsyms + k / 4, (uint16_t)(k % 4))) * (dev_outer / 3.0);

		for (int i = 0; i < n; i++)
			if (at + i >= 0 && at + i < (long)wave_n)
				wave[at + i] += lv * h[i];
	}
}

static void sample_tap(double hi_hz, double counts_per_khz, double off, double sigma, bool invert)
{
	static double lpf[2 * LPF_HALF + 1];
	uint32_t dec = FS / 8000;
	double sum = 0;

	for (int i = -LPF_HALF; i <= LPF_HALF; i++) {
		double x = 2 * M_PI * hi_hz / FS * i, w = 0.54 + 0.46 * cos(M_PI * i / LPF_HALF);

		lpf[i + LPF_HALF] = (i ? sin(x) / x : 1) * w;
		sum += lpf[i + LPF_HALF];
	}
	tap_n = 0;
	for (uint32_t j = 7 + LPF_HALF; j + LPF_HALF < wave_n; j += dec) {
		double v = 0;

		for (int i = -LPF_HALF; i <= LPF_HALF; i++)
			v += wave[j + (uint32_t)i] * lpf[i + LPF_HALF];
		v = (invert ? -v : v) / sum / 1000 * counts_per_khz + off + sigma * gauss();
		tap[tap_n++] = (int16_t)lround(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
}

static void out_chunk(const air_chunk_t *c, void *ctx)
{
	air_framer_rx(ctx, c);
}

// The tap through the soft modem and framer into an engine's receiver. Returns pages matched
static unsigned receive(uint16_t baud, double sigma, bool invert, uint32_t *inverted)
{
	static pocsag_engine_t e;
	static int16_t all[sizeof tap / sizeof tap[0] + 30000];
	static air_softmodem_t m;
	static air_framer_t fr;
	const air_mode_t *mode = pocsag_engine_mode(baud);
	uint32_t n = 0;

	sample_tap(baud == 1200 ? 2400 : 3600, 600, 200, sigma, invert);
	for (uint32_t j = 0; j < 8000; j++)	// 1 s without carrier: discriminator noise
		all[n++] = (int16_t)lround(200 + 4000 * gauss());
	for (uint32_t j = 0; j < tap_n; j++)
		all[n++] = tap[j];
	for (uint32_t j = 0; j < 8000; j++)
		all[n++] = (int16_t)lround(200 + 4000 * gauss());
	memset(&e, 0, sizeof e);
	pocsag_rx_init(&e.rx, on_page, NULL);	// the engine's receiver without a session
	ngot = 0;
	air_framer_init(&fr, mode, &e, e.frame, NULL, POCSAG_FRAME_SYMS);
	if (!air_softmodem_rx_open(&m, &mode->profile, 8000, 600, 0, out_chunk, &fr))
		return 0;
	for (uint32_t from = 0; from < n; from += 256)
		air_softmodem_rx(&m, all + from, (uint16_t)(n - from < 256 ? n - from : 256), 0x10000000u + from * 125u);
	pocsag_rx_end(&e.rx);
	if (inverted)
		*inverted = e.rx_inverted;
	return pages_matched();
}

static void testEndToEnd(uint16_t baud)
{
	static const double sigmas[] = { 0, 300, 600, 900, 1200, 1500, 1800 };
	static pocsag_page_t pages[3];
	uint32_t inv = 0;
	unsigned per = baud == 1200 ? 4 : 2;

	pages[0] = mk(2000035, 3, POCSAG_ALPHA, "POCSAG: prueba de transmision 73");
	pages[1] = mk(1234567, 0, POCSAG_NUMERIC, "0123456789");
	pages[2] = mk(165, 3, POCSAG_ALPHA, "x");
	pages_ref = pages;
	npages_ref = 3;
	CHECK(send(baud, pages, 3), "%u: sent", baud);
	// The preamble's 576 bits and whole batches, each bit `per` equal symbols
	CHECK(ntx % (per * 32) == 0 && ntx / per >= POCSAG_PREAMBLE_BITS + 3 * 17 * 32, "%u: %u symbols", baud, ntx);
	unsigned same = 0;
	for (uint32_t k = 0; k + per <= ntx; k += per)
		for (unsigned j = 1; j < per; j++)
			same += air_sym_get(txsyms + (k + j) / 4, (uint16_t)((k + j) % 4)) == air_sym_get(txsyms + k / 4, (uint16_t)(k % 4));
	CHECK(same == ntx / per * (per - 1), "%u: each bit repeated %u times", baud, per);
	modulate(4800, 4500);
	printf("  %u bit/s through the 4800 symbols/s RRC modulator, 8 kHz tap at 600 counts/kHz (outer level 2700):\n", baud);
	for (unsigned si = 0; si < sizeof sigmas / sizeof sigmas[0]; si++) {
		unsigned up = 0, down = 0;

		for (int t = 0; t < 4; t++) {
			up += receive(baud, sigmas[si], false, NULL);
			down += receive(baud, sigmas[si], true, &inv);
		}
		printf("    noise %4.0f counts: pages %2u/12, inverted tap %2u/12\n", sigmas[si], up, down);
		if (si < 3)
			CHECK(up == 12 && down == 12 && inv > 0, "%u: noise %.0f: pages %u inverted %u", baud, sigmas[si], up, down);
	}
}

int main(void)
{
	testCodewords();
	testLayout();
	testEndToEnd(1200);
	testEndToEnd(2400);
	printf("pocsagTest: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
