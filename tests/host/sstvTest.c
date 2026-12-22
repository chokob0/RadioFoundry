// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// SSTV receive (core/sstv/sstv.c) against pictures made here from the mode specifications: every mode, color bars,
// noise, a quiet tap, the sender's clock off, another sample rate. Checks the mode, the colors and the slant.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sstv/sstv.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define W 160u
#define H 120u
static sstv_t dec;
static uint8_t img[W * H];

// The sender: a tone at a time, its phase kept across tones
static struct {
	double rate, clock;	// samples a second; the sender's clock against true time
	double t, now, phase;	// microseconds sent, the next sample's time
	double amp, noise;
	uint32_t rng;
	int16_t buf[256];
	size_t n;
} tx;

static double noise(void)
{
	double a = 0;
	for (int i = 0; i < 4; i++) {
		tx.rng = tx.rng * 1664525u + 1013904223u;
		a += (double)(tx.rng >> 8) / 16777216.0 - 0.5;
	}
	return a;
}

static void flush(void)
{
	sstv_feed(&dec, tx.buf, tx.n);
	tx.n = 0;
}

static void tone(double hz, double us)
{
	tx.t += us * tx.clock;
	while (tx.now < tx.t) {
		tx.phase += 2.0 * M_PI * hz / tx.rate;
		double v = tx.amp * sin(tx.phase) + tx.noise * noise();
		tx.buf[tx.n++] = (int16_t)lrint(v);
		if (tx.n == sizeof tx.buf / sizeof tx.buf[0])
			flush();
		tx.now += 1e6 / tx.rate;
	}
}

static double px_hz(double v) { return 1500.0 + v * 800.0 / 255.0; }

// Bars: white, yellow, cyan, green, magenta, red, blue, black
static const uint8_t bars[8][3] = { { 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 255 }, { 0, 255, 0 },
				     { 255, 0, 255 }, { 255, 0, 0 }, { 0, 0, 255 }, { 0, 0, 0 } };
static void rgb_at(unsigned i, unsigned n, double c[3])
{
	const uint8_t *b = bars[i * 8u / n];
	for (int k = 0; k < 3; k++)
		c[k] = b[k];
}
// 0 Y, 1 R-Y, 2 B-Y (full range, as the decoder takes them)
static double ycc_at(unsigned i, unsigned n, int k)
{
	double c[3];
	rgb_at(i, n, c);
	double y = 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2];
	if (k == 0)
		return y;
	if (k == 1)
		return 128.0 + 0.5 * c[0] - 0.4187 * c[1] - 0.0813 * c[2];
	return 128.0 - 0.1687 * c[0] - 0.3313 * c[1] + 0.5 * c[2];
}

#define PX 320u
static void rgb_scan(int k, double us)
{
	for (unsigned i = 0; i < PX; i++) {
		double c[3];
		rgb_at(i, PX, c);
		tone(px_hz(c[k]), us / PX);
	}
}
static void ycc_scan(int k, double us)
{
	for (unsigned i = 0; i < PX; i++)
		tone(px_hz(ycc_at(i, PX, k)), us / PX);
}

static void vis(unsigned code)
{
	tone(1900, 300000);
	tone(1200, 10000);
	tone(1900, 300000);
	tone(1200, 30000);
	unsigned ones = 0;
	for (unsigned b = 0; b < 7; b++) {
		unsigned one = (code >> b) & 1u;
		ones += one;
		tone(one ? 1100 : 1300, 30000);
	}
	tone(ones & 1u ? 1100 : 1300, 30000);
	tone(1200, 30000);
}

enum { MARTIN, SCOTTIE, R36, R72, PD };
typedef struct {
	const char *name;
	unsigned vis, kind, lines;
	double color_us;
} tmode_t;
static const tmode_t modes[] = {
	{ "Martin M1", 44, MARTIN, 256, 146432 }, { "Martin M2", 40, MARTIN, 256, 73216 },
	{ "Scottie S1", 60, SCOTTIE, 256, 138240 }, { "Scottie S2", 56, SCOTTIE, 256, 88064 },
	{ "Scottie DX", 76, SCOTTIE, 256, 345600 }, { "Robot 36", 8, R36, 240, 0 }, { "Robot 72", 12, R72, 240, 0 },
	{ "PD90", 99, PD, 256, 170240 }, { "PD120", 95, PD, 496, 121600 }, { "PD180", 96, PD, 496, 183040 },
};

static void send(const tmode_t *m, unsigned lines)
{
	vis(m->vis);
	if (m->kind == SCOTTIE)
		tone(1200, 9000);
	unsigned scans = m->kind == PD ? lines / 2u : lines;
	for (unsigned l = 0; l < scans; l++) {
		switch (m->kind) {
		case MARTIN:
			tone(1200, 4862);
			tone(1500, 572);
			rgb_scan(1, m->color_us);
			tone(1500, 572);
			rgb_scan(2, m->color_us);
			tone(1500, 572);
			rgb_scan(0, m->color_us);
			tone(1500, 572);
			break;
		case SCOTTIE:
			tone(1500, 1500);
			rgb_scan(1, m->color_us);
			tone(1500, 1500);
			rgb_scan(2, m->color_us);
			tone(1200, 9000);
			tone(1500, 1500);
			rgb_scan(0, m->color_us);
			break;
		case R36:
			tone(1200, 9000);
			tone(1500, 3000);
			ycc_scan(0, 88000);
			tone(l & 1u ? 2300 : 1500, 4500);
			tone(1900, 1500);
			ycc_scan(l & 1u ? 2 : 1, 44000);
			break;
		case R72:
			tone(1200, 9000);
			tone(1500, 3000);
			ycc_scan(0, 138000);
			tone(1500, 4500);
			tone(1900, 1500);
			ycc_scan(1, 69000);
			tone(2300, 4500);
			tone(1900, 1500);
			ycc_scan(2, 69000);
			break;
		default:
			tone(1200, 20000);
			tone(1500, 2080);
			ycc_scan(0, m->color_us);
			ycc_scan(1, m->color_us);
			ycc_scan(2, m->color_us);
			ycc_scan(0, m->color_us);
			break;
		}
	}
	tone(0, 0);
	flush();
}

// A bar's color in a band of rows: each channel's mean over the bar's middle, from the 3-3-2 pixels
static void bar_mean(unsigned bar, unsigned y0, unsigned y1, double c[3])
{
	unsigned x0 = bar * W / 8u + 5u, x1 = (bar + 1u) * W / 8u - 5u, n = 0;
	c[0] = c[1] = c[2] = 0;
	for (unsigned y = y0; y < y1; y++)
		for (unsigned x = x0; x < x1; x++, n++) {
			uint8_t p = img[y * W + x];
			c[0] += ((p >> 5) & 7u) * 255.0 / 7.0;
			c[1] += ((p >> 2) & 7u) * 255.0 / 7.0;
			c[2] += (p & 3u) * 255.0 / 3.0;
		}
	for (int k = 0; k < 3; k++)
		c[k] /= n;
}

// The column where bar 3 (green) turns to bar 4 (magenta) in a row: red jumps there
static int edge_at(unsigned y)
{
	for (unsigned x = W / 4u; x < W * 3u / 4u; x++) {
		unsigned r = 0;
		for (unsigned k = 0; k < 4u; k++)
			r += (img[y * W + x + k] >> 5) & 7u;
		if (r >= 14u)
			return (int)x;
	}
	return -1;
}

static void run(const tmode_t *m, double rate, double clock, double amp, double nz, const char *what)
{
	memset(&tx, 0, sizeof tx);
	tx.rate = rate;
	tx.clock = clock;
	tx.amp = amp;
	tx.noise = nz;
	tx.rng = 7;
	CHECK(sstv_init(&dec, (uint32_t)rate, img, W, H), "init");
	tone(0, 200000);	// silence first
	send(m, m->lines);
	tone(0, 1000000);
	flush();
	CHECK(strcmp(sstv_mode_name(&dec), m->name) == 0, "%s %s: mode %s", m->name, what, sstv_mode_name(&dec));
	CHECK(dec.state == SSTV_DONE, "%s %s: state %u line %u", m->name, what, dec.state, dec.line);
	CHECK(sstv_lines_done(&dec) == m->lines, "%s %s: lines %u", m->name, what, sstv_lines_done(&dec));
	int bad = 0;
	for (unsigned b = 0; b < 8u; b++) {
		double c[3];
		bar_mean(b, 10, H - 10, c);
		for (int k = 0; k < 3; k++)
			if (fabs(c[k] - bars[b][k]) > 70.0) {
				bad++;
				if (bad < 4)
					printf("  %s %s bar %u ch %d: %.0f want %u\n", m->name, what, b, k, c[k], bars[b][k]);
			}
	}
	CHECK(bad == 0, "%s %s: %d channels off", m->name, what, bad);
	int top = edge_at(8), bottom = edge_at(H - 8);
	CHECK(top > 0 && bottom > 0 && abs(top - bottom) <= 2, "%s %s: slant, edge at %d then %d", m->name, what, top,
	      bottom);
}

int main(void)
{
	for (size_t i = 0; i < sizeof modes / sizeof modes[0]; i++) {
		const tmode_t *m = &modes[i];
		run(m, 8000, 1.0, 12000, 0, "clean");
		run(m, 8000, 1.004, 400, 60, "clock +0.4 %, quiet, noise");
		run(m, 9146, 0.997, 3000, 300, "9146 Hz, clock -0.3 %, noise");
	}

	// An unknown mode's header: heard, nothing drawn
	memset(&tx, 0, sizeof tx);
	tx.rate = 8000;
	tx.clock = 1;
	tx.amp = 8000;
	CHECK(sstv_init(&dec, 8000, img, W, H), "init");
	vis(0x55);
	tone(1500, 500000);
	flush();
	CHECK(dec.last_vis == 0x55 && dec.state == SSTV_WAIT, "unknown VIS: %02x state %u", dec.last_vis, dec.state);

	// The signal stops halfway: the picture ends, the next header is heard
	memset(&tx, 0, sizeof tx);
	tx.rate = 8000;
	tx.clock = 1;
	tx.amp = 8000;
	CHECK(sstv_init(&dec, 8000, img, W, H), "init");
	send(&modes[0], 40);
	tone(0, 15000000);
	flush();
	CHECK(dec.state == SSTV_DONE && dec.line < 60u, "stopped: state %u line %u", dec.state, dec.line);
	send(&modes[5], 240);
	tone(0, 1000000);
	flush();
	CHECK(strcmp(sstv_mode_name(&dec), "Robot 36") == 0 && dec.pictures == 2u, "next picture: %s %u",
	      sstv_mode_name(&dec), dec.pictures);

	// Bad parameters
	CHECK(!sstv_init(&dec, 8000, img, SSTV_W_MAX + 1u, H), "too wide");
	CHECK(!sstv_init(&dec, 2000, img, W, H), "rate");

	printf("sstvTest: %d checks, %d failed; decoder %zu B\n", checks, failures, sizeof(sstv_t));
	return failures != 0;
}
