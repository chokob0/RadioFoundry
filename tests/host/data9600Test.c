// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// 9600 bit/s receive (core/data9600) and AIS messages (core/ais): published AIVDM sentences both ways, then frames
// through a modeled radio: Gaussian FSK at 96 kHz complex, carrier offset, noise, the channel filter, a limiter
// discriminator, the tap at its rate and level. With a WAV argument it only decodes that file (packet, or AIS with
// -a), and with -w FILE it writes a test signal, to compare with other decoders.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data9600/fsk9600.h"
#include "ais/ais.h"

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double gauss(void)
{
	double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
	return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

// --- AIS text ---
static size_t unarmor(const char *s, uint8_t fill, uint8_t *out)
{
	uint32_t nb = 0;
	memset(out, 0, 64);
	for (; *s; s++) {
		uint8_t v = (uint8_t)(*s - 48);
		if (v > 40) v -= 8;
		for (int b = 5; b >= 0; b--, nb++) out[nb / 8] |= (uint8_t)(((v >> b) & 1) << (7 - nb % 8));
	}
	return (nb - fill) / 8;
}

static void aisTest(void)
{
	uint8_t m[64];
	char s[AIS_SENTENCE_MAX];
	ais_msg_t a;
	size_t n = unarmor("177KQJ5000G?tO`K>RA1wUbN0TKH", 0, m);

	CHECK(n == 21 && ais_parse(m, n, &a), "type 1");
	CHECK(a.type == 1 && a.mmsi == 477553000u && a.status == 5, "%u %u %u", a.type, a.mmsi, a.status);
	CHECK(abs(a.lat_e6 - 47582833) < 2 && abs(a.lon_e6 + 122345833) < 2, "%d %d", a.lat_e6, a.lon_e6);
	CHECK(a.speed_x10 == 0 && a.course_x10 == 510 && a.heading == 181, "%u %u %u", a.speed_x10, a.course_x10, a.heading);
	CHECK(ais_sentence(m, n, 'B', 0, 0, s) && !strcmp(s, "!AIVDM,1,1,,B,177KQJ5000G?tO`K>RA1wUbN0TKH,0*5C"), "%s", s);
	CHECK(ais_sentence(m, n, 'B', 0, 1, s) == 0, "one part");

	n = unarmor("55?MbV02;H;s<HtKR20EHE:0@T4@Dn2222222216L961O5Gf0NSQEp6ClRp888888888880", 2, m);
	CHECK(n == 53 && ais_parse(m, n, &a), "type 5, %zu bytes", n);
	CHECK(a.mmsi == 351759000u && !strcmp(a.name, "EVER DIADEM") && !strcmp(a.call, "3FOF8") &&
	      !strcmp(a.dest, "NEW YORK") && a.ship_type == 70, "%u '%s' '%s' '%s' %u", a.mmsi, a.name, a.call, a.dest, a.ship_type);
	CHECK(ais_sentence(m, n, 'A', 1, 0, s) && !strcmp(s, "!AIVDM,2,1,1,A,55?MbV02;H;s<HtKR20EHE:0@T4@Dn2222222216L961O5Gf0NSQEp6ClRp8,0*1C"), "%s", s);
	CHECK(ais_sentence(m, n, 'A', 1, 1, s) && !strcmp(s, "!AIVDM,2,2,1,A,88888888880,2*25"), "%s", s);
	CHECK(!ais_parse(m, 30, &a), "a short type 5");
	memset(m, 0, sizeof m);
	CHECK(!ais_parse(m, 21, &a), "all zero");
	for (int i = 0; i < 20000; i++) {	// anything: no crash, text ends
		n = (size_t)(rand() % 64);
		for (size_t k = 0; k < n; k++) m[k] = (uint8_t)rand();
		if (ais_parse(m, n, &a)) CHECK(strlen(a.name) <= 20 && strlen(a.call) <= 7 && strlen(a.dest) <= 20, "text");
	}
}

// --- The modeled radio ---
#define FS	96000
#define SPB	10
typedef struct { fsk9600_kind_t kind; double ebn0, offset_hz, ppm, gain; uint32_t rate; bool invert; } chan_t;

static unsigned got;
static const uint8_t *want;
static size_t want_n;
static unsigned wrong;
static void on_frame(const uint8_t *f, size_t n, void *ctx)
{
	(void)ctx;
	if (n == want_n && !memcmp(f, want, n)) got++; else wrong++;
}

static size_t line_bits(fsk9600_kind_t kind, const uint8_t *f, size_t n, uint8_t *out)
{
	uint8_t buf[1024];
	hdlc_enc_t e;
	size_t k = 0;
	uint32_t scr = 0;

	hdlc_enc_init(&e, buf, sizeof buf);
	if (kind == FSK9600_AIS) {
		for (int i = 0; i < 24; i++) out[k++] = (uint8_t)((i / 2) & 1);	// 0101... after NRZI: level changes every 2nd bit
		e.level = out[k - 1];
		hdlc_enc_flags(&e, 1);
	} else {
		hdlc_enc_flags(&e, 30);
	}
	hdlc_enc_frame(&e, f, n);
	hdlc_enc_flags(&e, 2);
	for (uint32_t i = 0; i < e.nbits; i++) {
		uint32_t b = hdlc_tone_bit(buf, i);
		if (kind == FSK9600_PACKET) {
			b ^= ((scr >> 11) ^ (scr >> 16)) & 1u;
			scr = scr << 1 | b;
		}
		out[k++] = (uint8_t)b;
	}
	return k;
}

// The discriminator tap's samples of noise, one burst, noise. Returns how many (malloc'd)
static size_t radio(const chan_t *c, const uint8_t *frame, size_t n, int16_t **out)
{
	static uint8_t bits[9000];
	size_t nb = line_bits(c->kind, frame, n, bits), lead = 60, tail = 40, total = (lead + nb + tail) * SPB;
	double dev = c->kind == FSK9600_AIS ? 2400 : 3000, bt = c->kind == FSK9600_AIS ? 0.4 : 0.5;
	double g[4 * SPB + 1], gs = 0, h[65], hs = 0, sigma = sqrt(log(2)) / (2 * M_PI * bt) * SPB;
	double *i = calloc(total + 70, 8), *q = calloc(total + 70, 8), *d = calloc(total + 70, 8), ph = 0;
	double amp = sqrt(2.0 * pow(10, c->ebn0 / 10) / SPB);	// noise of unit variance a rail

	for (int k = 0; k <= 4 * SPB; k++) gs += g[k] = exp(-0.5 * pow((k - 2 * SPB) / sigma, 2));
	double fc = 7500.0 / FS;				// a 15 kHz wide channel filter
	for (int k = 0; k <= 64; k++) {
		double x = k - 32;
		hs += h[k] = (x == 0 ? 2 * fc : sin(2 * M_PI * fc * x) / (M_PI * x)) * (0.54 + 0.46 * cos(M_PI * x / 32));
	}
	for (size_t t = 0; t < total; t++) {
		double f = 0;
		bool on = t >= lead * SPB && t < (lead + nb) * SPB;
		if (on) {
			for (int k = 0; k <= 4 * SPB; k++) {
				long b = ((long)(t - lead * SPB) - k + 2 * SPB);
				b = b < 0 ? 0 : b / SPB;
				if (b >= (long)nb) b = (long)nb - 1;
				f += g[k] / gs * (bits[b] ? 1 : -1);
			}
		}
		ph += 2 * M_PI * (f * dev * (c->invert ? -1 : 1) + c->offset_hz) / FS;
		i[t] = (on ? amp * cos(ph) : 0) + gauss();
		q[t] = (on ? amp * sin(ph) : 0) + gauss();
	}
	double pi = 0, pq = 0;
	for (size_t t = 0; t < total; t++) {
		double a = 0, b = 0;
		for (int k = 0; k <= 64 && (size_t)k <= t; k++) { a += h[k] / hs * i[t - (size_t)k]; b += h[k] / hs * q[t - (size_t)k]; }
		d[t] = atan2(b * pi - a * pq, a * pi + b * pq) * FS / (2 * M_PI);	// Hz
		pi = a; pq = b;
	}
	// The tap: its own low pass (about 10 kHz, one pole each) and rate
	double step = (double)FS / c->rate * (1 + c->ppm * 1e-6), y1 = 0, y2 = 0, pos = 0;
	size_t m = 0;
	int16_t *o = malloc((size_t)(total / step + 4) * 2);
	for (size_t t = 0; t < total; t++) {
		double py = y2;
		y1 += 0.48 * (d[t] - y1);
		y2 += 0.48 * (y1 - y2);
		while (pos <= (double)t) {
			double v = (py + (y2 - py) * (pos - (double)t + 1)) * c->gain;
			o[m++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
			pos += step;
		}
	}
	free(i); free(q); free(d);
	*out = o;
	return m;
}

static unsigned run(const chan_t *c, unsigned n, size_t len)
{
	fsk9600_t *d = malloc(sizeof *d);
	uint8_t f[300];

	got = wrong = 0;
	CHECK(fsk9600_init(d, c->kind, c->rate, on_frame, NULL), "rate %u", c->rate);
	for (unsigned k = 0; k < n; k++) {
		int16_t *s;
		for (size_t b = 0; b < len; b++) f[b] = (uint8_t)rand();
		want = f;
		want_n = len;
		size_t m = radio(c, f, len, &s);
		for (size_t at = 0; at < m; at += 100) fsk9600_rx(d, s + at, m - at < 100 ? m - at : 100);	// as a tap gives them
		free(s);
	}
	free(d);
	return got;
}

static void radioTest(void)
{
	static const uint32_t rates[] = { 24000, 32000, 48000 };
	for (int kind = 0; kind < 2; kind++) {
		size_t len = kind == FSK9600_AIS ? 21 : 80;
		const char *nm = kind == FSK9600_AIS ? "AIS" : "packet";
		for (unsigned r = 0; r < 3; r++) {
			chan_t c = { .kind = (fsk9600_kind_t)kind, .ebn0 = 25, .rate = rates[r], .gain = 2 };
			unsigned k = run(&c, 40, len);
			CHECK(k >= (kind ? 36u : 40u) && wrong == 0, "%s at %u Hz: %u of 40", nm, rates[r], k);
		}
		chan_t c = { .kind = (fsk9600_kind_t)kind, .ebn0 = 25, .rate = 32000, .gain = 2, .invert = true };
		CHECK(run(&c, 40, len) >= (kind ? 36u : 40u), "%s inverted: %u", nm, got);
		c.offset_hz = 500; c.ppm = 60;
		CHECK(run(&c, 40, len) > 35, "%s 500 Hz off, 60 ppm: %u", nm, got);
		c.offset_hz = -500; c.ppm = -60; c.gain = 0.2;	// and a weak tap
		CHECK(run(&c, 40, len) > 35, "%s -500 Hz, -60 ppm, low level: %u", nm, got);
		c.gain = 5; c.offset_hz = 0;			// noise clips, the signal doesn't
		CHECK(run(&c, 40, len) > 35, "%s high level: %u", nm, got);
	}
	fsk9600_t d;
	CHECK(!fsk9600_init(&d, FSK9600_AIS, 8000, NULL, NULL), "8 kHz refused");
}

static void sweep(void)
{
	for (int kind = 0; kind < 2; kind++) {
		for (int off = 0; off <= 800; off += 400) {
			printf("%s %d Hz off:", kind ? "AIS" : "packet", off);
			for (int e = 10; e <= 20; e += 2) {
				chan_t c = { .kind = (fsk9600_kind_t)kind, .ebn0 = e, .rate = 32000, .gain = 2, .offset_hz = off };
				printf("  %d dB %u%%", e, run(&c, 200, kind ? 21 : 80) / 2);
			}
			printf("\n");
		}
	}
}

// --- WAV (mono, 16 bit) ---
static void print_frame(const uint8_t *f, size_t n, void *ctx)
{
	ais_msg_t a;
	if (ctx != NULL && ais_parse(f, n, &a)) printf("AIS %u mmsi %u %s\n", a.type, a.mmsi, a.name);
	else printf("frame %zu bytes\n", n);
	got++;
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "-s")) { sweep(); return 0; }
	if (argc > 2 && !strcmp(argv[1], "-w")) {	// -w FILE ebn0: 100 packets of 80 bytes at 48 kHz, raw samples
		FILE *o = fopen(argv[2], "wb");
		chan_t c = { .ebn0 = argc > 3 ? atof(argv[3]) : 25, .rate = 48000, .gain = 2 };
		for (int k = 0; k < 100; k++) {
			uint8_t f[80] = { 'A' << 1, 'P' << 1, 'R' << 1, 'S' << 1, ' ' << 1, ' ' << 1, 0x60, 'N' << 1, '0' << 1, 'C' << 1,
					  'A' << 1, 'L' << 1, 'L' << 1, 0x61, 3, 0xF0 };
			int16_t *s;
			for (int b = 16; b < 80; b++) f[b] = (uint8_t)(32 + rand() % 90);
			size_t m = radio(&c, f, 80, &s);
			fwrite(s, 2, m, o);
			free(s);
		}
		fclose(o);
		return 0;
	}
	if (argc > 1) {
		bool ais = !strcmp(argv[1], "-a");
		FILE *i = fopen(argv[ais ? 2 : 1], "rb");
		uint8_t h[44];
		int16_t s[512];
		static fsk9600_t d;
		size_t n;
		if (i == NULL || fread(h, 1, 44, i) != 44) return 1;
		uint32_t rate = h[24] | h[25] << 8 | (uint32_t)h[26] << 16;
		if (!fsk9600_init(&d, ais ? FSK9600_AIS : FSK9600_PACKET, rate, print_frame, ais ? &d : NULL)) return 1;
		while ((n = fread(s, 2, 512, i)) > 0) fsk9600_rx(&d, s, n);
		printf("%u frames\n", got);
		return 0;
	}
	srand(9600);
	aisTest();
	radioTest();
	printf("data9600Test: %d checks, %d failures\n", checks, failures);
	return failures != 0;
}
