// SPDX-License-Identifier: GPL-3.0-or-later
// TETRA downlink (core/tetra): a made-up cell is coded, modulated (pi/4-DQPSK, root raised cosine 0.35), turned into
// an FM discriminator's 32 kHz samples and received back; then the parser gets blocks of noise with a right CRC
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "tetra/tetra_code.h"
#include "tetra/tetra_dl.h"
#include "tetra/tetra_fm.h"
#include "tetra/tetra_tea.h"
#include "tetraSignal.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define MCC	901
#define MNC	9999
#define CC	17
#define BURSTS	300
#define GROUP	1234567u
#define TALKER	7654321u
#define MARKER	21

static uint8_t tx[BURSTS * 510];
static uint32_t ntx;

static uint32_t cell_code(void) { return (((uint32_t)MCC << 20 | (uint32_t)MNC << 6 | CC) << 2) | 3u; }

// The access assignment, Reed-Muller (30,14) coded
static void aach(unsigned v, uint8_t *b)
{
	// Rows of 8.2.3.2's generator, first parity bit on top
	static const char *const row[14] = {
		"1001101101100000", "0010110111100000", "1111110000100000", "1110000000111100",
		"1001100000111010", "0101010000110110", "0010110000101110", "1111111111011111",
		"1000001100111001", "0100001010110101", "0010000110101101", "0001001001110011",
		"0000100101101011", "0000010011100111",
	};
	uint8_t p[16] = { 0 };

	for (unsigned i = 0; i < 14; i++) {
		b[i] = (v >> (13 - i)) & 1u;
		for (unsigned j = 0; j < 16; j++)
			p[j] ^= b[i] & (uint8_t)(row[i][j] - '0');
	}
	memcpy(b + 14, p, 16);
	scramble(b, 30, cell_code());
}

static uint8_t *burst_new(void)
{
	uint8_t *b = tx + ntx;

	for (unsigned i = 0; i < 510; i++)
		b[i] = rnd() & 1u;
	ntx += 510;
	return b;
}

static void sync_burst(unsigned tn, unsigned fn, unsigned mn)
{
	uint8_t *b = burst_new(), d[60] = { 0 };

	bits_put(d, 4, CC, 6);
	bits_put(d, 10, tn - 1, 2);
	bits_put(d, 12, fn, 5);
	bits_put(d, 17, mn, 6);
	bits_put(d, 31, MCC, 10);
	bits_put(d, 41, MNC, 14);
	encode(d, 120, 11, 3, b + 94);
	train(b + 214, 0x30673A7067ull, 38);
}

static void normal_burst(const uint8_t *full, const uint8_t *h1, const uint8_t *h2, unsigned access)
{
	uint8_t *b = burst_new(), c[432], a[30];

	if (full) {
		encode(full, 432, 103, cell_code(), c);
		memcpy(b + 14, c, 216);
		memcpy(b + 282, c + 216, 216);
	}
	if (h1)
		encode(h1, 216, 101, cell_code(), b + 14);
	if (h2)
		encode(h2, 216, 101, cell_code(), b + 282);
	aach(access, a);
	memcpy(b + 230, a, 14);
	memcpy(b + 266, a + 14, 16);
	train(b + 244, h1 ? 0x1E90DEu : 0x343A74u, 22);
}

static void build(void)
{
	uint8_t si[124] = { 0 }, mr[268] = { 0 }, enc[268] = { 0 };
	unsigned p, t0;

	ntx = 0;
	bits_put(si, 0, 2, 2);			// broadcast, SYSINFO
	bits_put(si, 4, 3621, 12);		// 490.525 MHz: band 4, 12.5 kHz up
	bits_put(si, 16, 4, 4);
	bits_put(si, 20, 3, 2);
	bits_put(si, 82, 4242, 14);

	// MAC-RESOURCE: group + usage marker, channel allocation, D-TX-GRANTED with the talker
	bits_put(mr, 13, 6, 3);
	p = bits_put(mr, 16, GROUP, 24);
	p = bits_put(mr, p, MARKER, 6);
	p = bits_put(mr, p, 0, 2);
	p = bits_put(mr, p, 1, 1);		// allocation: replace, timeslot 2, both ways, no extension
	p = bits_put(mr, p, 0, 2);
	p = bits_put(mr, p, 4, 4);
	p = bits_put(mr, p, 3, 2);
	p = bits_put(mr, p, 0, 2);
	p = bits_put(mr, p, 3621, 12);
	p = bits_put(mr, p, 0, 1);
	p = bits_put(mr, p, 1, 2);
	t0 = p = bits_put(mr, p, 2, 4) - 0;	// monitoring pattern's end is here: BL-UDATA
	p = bits_put(mr, p, 2, 3);
	p = bits_put(mr, p, TETRA_D_TX_GRANTED, 5);
	p = bits_put(mr, p, 777, 14);
	p = bits_put(mr, p, 0, 5);
	p = bits_put(mr, p, 1, 1);
	p = bits_put(mr, p, 0, 1);
	p = bits_put(mr, p, 1, 1);
	p = bits_put(mr, p, 1, 2);
	p = bits_put(mr, p, TALKER, 24);
	(void)t0;
	if (p & 7u) {				// fill bits to the octet
		mr[2] = 1;
		mr[p++] = 1;
		while (p & 7u)
			p++;
	}
	bits_put(mr, 7, p / 8, 6);

	memcpy(enc, mr, sizeof enc);		// the same under air interface encryption
	bits_put(enc, 4, 2, 2);

	for (unsigned i = 0; i < BURSTS; i++) {
		unsigned tn = i % 4 + 1, fn = i / 4 % 18 + 1, mn = i / 72 + 1;

		if (tn == 1 && i % 8 == 0)
			sync_burst(tn, fn, mn);
		else if (tn == 1)
			normal_burst(i % 16 == 4 ? mr : enc, NULL, NULL, 0);
		else if (tn == 2 && fn != 18)	// frame 18 is control on every timeslot
			normal_burst(NULL, NULL, NULL, 1u << 12 | MARKER << 6 | MARKER);
		else if (tn == 3)
			normal_burst(NULL, si, si, 0);
		else
			normal_burst(mr, NULL, NULL, 1u << 12 | 1u << 6);
	}
}

static struct {
	unsigned n, clear, encr, bad;
} seen;

static void on_res(void *ctx, const tetra_res_t *r)
{
	(void)ctx;
	seen.n++;
	if (r->ssi != GROUP || r->usage_marker != MARKER || r->addr_type != 6)
		seen.bad++;
	if (r->enc) {
		seen.encr++;
		if (r->alloc || r->party || r->pdu != TETRA_PDU_NONE)
			seen.bad++;		// ciphertext read as clear
	} else {
		seen.clear++;
		if (!r->alloc || r->timeslots != 4 || r->carrier != 3621 || r->pdu != TETRA_D_TX_GRANTED ||
		    r->call_id != 777 || r->party != TALKER)
			seen.bad++;
	}
}

static void receive(double counts, double off_hz, double noise, bool good)
{
	static int16_t pcm[BURSTS * 510];
	static tetra_fm_t fm;
	static tetra_dl_t dl;
	uint8_t d[64];
	unsigned n = modulate(tx, ntx, NULL, NULL, 0, pcm, counts, off_hz, noise);

	memset(&seen, 0, sizeof seen);
	CHECK(tetra_fm_open(&fm, 32000, 500, NULL, 0), "open");
	tetra_dl_init(&dl, on_res, NULL);
	for (unsigned i = 0; i + 64 <= n; i += 64) {
		unsigned k = tetra_fm_rx(&fm, pcm + i, 64, d);

		for (unsigned j = 0; j < k; j++)
			tetra_dl_rx(&dl, d[j]);
	}
	if (!good) {
		CHECK(seen.bad == 0, "noise: %u wrong resources", seen.bad);
		return;
	}
	CHECK(dl.valid && dl.mcc == MCC && dl.mnc == MNC && dl.cc == CC, "cell %u/%u/%u", dl.mcc, dl.mnc, dl.cc);
	CHECK(dl.sysinfo && dl.main_hz == 490537500u && dl.la == 4242, "sysinfo %u Hz LA %u", dl.main_hz, dl.la);
	CHECK(dl.bursts > BURSTS - 12 && dl.crc_bad == 0 && dl.crc_good > 250, "%u bursts, crc %u good %u bad", dl.bursts,
	      dl.crc_good, dl.crc_bad);
	CHECK(dl.time_ok && dl.slot[0] == 2 && dl.slot[1] == MARKER && dl.slot[2] == 2 && dl.slot[3] == 1,
	      "timeslots %u %u %u %u", dl.slot[0], dl.slot[1], dl.slot[2], dl.slot[3]);
	CHECK(dl.traffic > 50, "%u traffic slots", dl.traffic);
	CHECK(seen.clear > 70 && seen.encr > 10 && seen.bad == 0, "resources: %u clear, %u encrypted, %u wrong", seen.clear,
	      seen.encr, seen.bad);
	CHECK(abs(tetra_fm_off_hz(&fm) - (int)off_hz) < 150, "offset %d for %.0f Hz", tetra_fm_off_hz(&fm), off_hz);
}

static void testNoiseBlocks(void)
{
	static tetra_dl_t dl;
	uint8_t d[268];

	tetra_dl_init(&dl, NULL, NULL);
	for (unsigned k = 0; k < 60; k++) {
		ntx = 0;
		sync_burst(1, 1, 1);
		while (ntx < sizeof tx - 510) {
			for (unsigned i = 0; i < sizeof d; i++)
				d[i] = rnd() & 1u;
			d[0] = 0;			// MAC-RESOURCE, or a fragment
			d[4] = d[5] = 0;		// clear: the parser goes all the way
			d[1] = (rnd() & 3u) == 0;
			if (rnd() & 1u)
				normal_burst(d, NULL, NULL, 0);
			else
				normal_burst(NULL, d, d + 124, 0);
		}
		for (unsigned i = 0; i < ntx / 2; i++)
			tetra_dl_rx(&dl, (uint8_t)(tx[2 * i] * 2 + tx[2 * i + 1]));
	}
	CHECK(dl.crc_good > 15000 && dl.resources > 1500 && dl.nb_n <= TETRA_NB_MAX, "%u blocks, %u resources", dl.crc_good,
	      dl.resources);
}

// Weak errors: with how sure each bit is, a block comes out that without it doesn't; and an access assignment too far gone
// for its code, seen before
static void testSure(void)
{
	static uint8_t bits[432], coded[54], sure[432], out[36];
	static uint16_t surv[TETRA_CODE_SURV];
	static tetra_dl_t dl;
	unsigned hard = 0, soft = 0;

	for (unsigned k = 0; k < 200; k++) {
		uint8_t d[268];

		for (unsigned i = 0; i < sizeof d; i++)
			d[i] = rnd() & 1u;
		encode(d, 432, 103, 0, bits);
		for (unsigned i = 0; i < 432; i++) {
			bool wrong = rnd() % 25u == 0;

			sure[i] = wrong ? rnd() % 4u : 2u + rnd() % 6u;
			tetra_put(coded, i, bits[i] ^ wrong);
		}
		hard += tetra_decode(coded, NULL, 432, surv, out);
		if (tetra_decode(coded, sure, 432, surv, out)) {
			soft++;
			for (unsigned i = 0; i < sizeof d; i++)
				CHECK(tetra_get(out, i) == d[i], "bit %u", i);
		}
	}
	CHECK(soft > 170 && hard < 80, "of 200 blocks %u, without it %u", soft, hard);

	tetra_dl_init(&dl, NULL, NULL);
	ntx = 0;
	sync_burst(1, 1, 1);
	for (unsigned k = 0; k < 40; k++) {
		uint8_t *b = tx + ntx;

		normal_burst(NULL, NULL, NULL, 1u << 12 | MARKER << 6);
		for (unsigned i = 0; k > 4 && i < 5; i++)
			b[230 + (k * 7 + i * 3) % 14] ^= 1u;
	}
	for (unsigned i = 0; i < ntx / 2; i++)
		tetra_dl_rx(&dl, (uint8_t)(tx[2 * i] * 2 + tx[2 * i + 1]));
	CHECK(dl.traffic >= 39 && !dl.crc_bad, "%u traffic slots, %u bad blocks", dl.traffic, dl.crc_bad);
}

// A training sequence lost in noise: the burst is read where the cadence puts it, its speech and blocks whole
static void testUnseen(void)
{
	static tetra_dl_t dl;

	tetra_dl_init(&dl, NULL, NULL);
	ntx = 0;
	sync_burst(1, 1, 1);
	for (unsigned k = 0; k < 40; k++) {
		uint8_t *b = tx + ntx;

		normal_burst(NULL, NULL, NULL, 1u << 12 | MARKER << 6);
		for (unsigned i = 0; k > 2 && k % 4u == 0 && i < 22; i++)
			b[244 + i] = rnd() & 1u;	// noise in its place
	}
	for (unsigned i = 0; i < ntx / 2; i++)
		tetra_dl_rx(&dl, (uint8_t)(tx[2 * i] * 2 + tx[2 * i + 1]));
	CHECK(dl.traffic >= 39 && !dl.crc_bad && dl.time_ok, "%u traffic slots, %u bad blocks", dl.traffic, dl.crc_bad);
}

// Bursts lost past MISSED_MAX: the count goes on, and a burst on it keeps the time; one off it (samples lost) gives
// it up until a sync burst. Noise passes for a burst now and then where one is due, which keeps the count going
static void coast(unsigned shift, unsigned lost, bool keeps)
{
	static tetra_dl_t dl;
	unsigned n = 1;

	tetra_dl_init(&dl, NULL, NULL);
	ntx = 0;
	sync_burst(1, 1, 1);
	for (; n < 8; n++)
		normal_burst(NULL, NULL, NULL, 1u << 12 | MARKER << 6);
	for (unsigned k = 0; k < lost * 510 + shift; k++, n += (k % 510) == 0)
		tx[ntx++] = rnd() & 1u;
	for (unsigned k = 0; k < 8; k++, n++)
		normal_burst(NULL, NULL, NULL, 1u << 12 | MARKER << 6);
	for (unsigned i = 0; i < ntx / 2; i++)
		tetra_dl_rx(&dl, (uint8_t)(tx[2 * i] * 2 + tx[2 * i + 1]));
	if (keeps)
		CHECK(dl.time_ok && dl.fn == 1 + (n - 1) / 4 % 18 && dl.tn == 1 + (n - 1) % 4, "%u lost, %u bits off: slot %u/%u after %u",
		      lost, shift, dl.fn, dl.tn, n);
	else
		CHECK(!dl.time_ok, "%u lost, %u bits off: the time is given up", lost, shift);
}

static void testCoast(void)
{
	coast(0, 12, true);
	coast(2, 30, true);
	coast(200, 12, false);
	coast(1, 80, true);
}

// Speech that looks like a training sequence, whole or a bit off: no burst, and the count of slots goes on
static void testLookalikes(void)
{
	static const uint32_t seq[2] = { 0x343A74u, 0x1E90DEu };
	static tetra_dl_t dl;

	tetra_dl_init(&dl, NULL, NULL);
	ntx = 0;
	sync_burst(1, 1, 1);
	unsigned n = 1;
	for (; ntx + 510 <= sizeof tx && n < 60; n++) {
		uint8_t *b = tx + ntx;

		normal_burst(NULL, NULL, NULL, 1u << 12 | MARKER << 6);
		for (unsigned i = 0; i < 216; i++) {
			b[14 + i] = rnd() & 1u;
			b[282 + i] = rnd() & 1u;
		}
		train(b + 20 + n, seq[n & 1u], 22);
		train(b + 290 + n, seq[n & 1u] ^ (n & 2u), 22);
	}
	for (unsigned i = 0; i < ntx / 2; i++)
		tetra_dl_rx(&dl, (uint8_t)(tx[2 * i] * 2 + tx[2 * i + 1]));
	CHECK(dl.bursts == n, "%u bursts of %u", dl.bursts, n);
	CHECK(dl.time_ok && dl.fn == 1 + (n - 1) / 4 && dl.tn == 1 + (n - 1) % 4, "slot %u/%u after %u", dl.fn, dl.tn, n);
}

static struct {
	unsigned got, filled, wrong;
} speech;

static void on_speech(void *ctx, uint8_t um, const uint8_t slot[54], const uint8_t *sure, bool stolen)
{
	(void)ctx;
	(void)sure;
	(void)stolen;
	speech.got += slot != NULL;
	speech.filled += slot == NULL;
	speech.wrong += um != MARKER;
}

// Calls on three timeslots, one listened to: each of its timeslots gives speech or a place to fill in, also one whose
// burst is lost, whose access assignment has errors or that is all signaling. When the call leaves it, nothing more
static void testFill(void)
{
	static tetra_dl_t dl;
	unsigned due = 0, lost = 0, n = 0;
	uint8_t none[124] = { 0 };

	tetra_dl_init(&dl, NULL, NULL);
	dl.on_slot = on_speech;
	dl.only_um = MARKER;
	memset(&speech, 0, sizeof speech);
	ntx = 0;
	for (; n < 280; n++) {
		unsigned tn = n % 4 + 1, fn = n / 4 % 18 + 1;
		uint8_t *b = tx + ntx;

		if (tn == 1 || fn == 18) {
			sync_burst(tn, fn, n / 72 + 1);
			continue;
		}
		bool mine = tn == 2, ends = n >= 240;
		unsigned what = mine && n > 8 && !ends ? n / 4 % 8 : 0;

		if (what == 5)		// all of it signaling
			normal_burst(NULL, none, none, 1u << 12 | MARKER << 6);
		else
			normal_burst(NULL, NULL, NULL, ends && mine ? 0u : 1u << 12 | (MARKER + tn - 2) << 6);
		if (what == 3)		// no burst seen
			for (unsigned i = 230; i < 282; i++)
				b[i] = rnd() & 1u;
		for (unsigned i = 0; what == 1 && i < 6; i++)
			b[230 + 2 * i] ^= 1u;
		due += mine && !ends;
		lost += what == 3;
	}
	for (unsigned i = 0; i < ntx / 2; i++)
		tetra_dl_rx(&dl, (uint8_t)(tx[2 * i] * 2 + tx[2 * i + 1]));
	CHECK(!speech.wrong && speech.got + speech.filled == due, "%u timeslots, %u with speech, %u filled, %u another's", due,
	      speech.got, speech.filled, speech.wrong);
	// A burst not seen is read where the cadence puts it: its speech comes out unless the noise took it too
	CHECK(speech.filled == dl.filled && speech.filled <= lost && lost > 0, "%u filled of %u not seen", speech.filled, lost);
	CHECK(dl.time_ok, "in step");
}

// ---- Air interface encryption: a cell with the key put in, and without it ----

#define HN	0x4321u		// the cell's hyperframe
static const uint8_t KEY[TETRA_KEY_BYTES] = { 0x13, 0x57, 0x9B, 0xDF, 0x02, 0x46, 0x8A, 0xCE, 0xF1, 0x0E };
static struct {
	unsigned clear, dec, enc, wrong, slots, ks_bad, ks_none;
} crypt;
static tetra_tea_t crypt_alg;
static tetra_dl_t crypt_dl;

// The key stream as the network makes it, for a timeslot of the main carrier
static void kss(unsigned tn, unsigned fn, unsigned mn, uint8_t ks[TETRA_KS_BYTES])
{
	uint8_t eck[TETRA_KEY_BYTES];

	tetra_tb5(KEY, 3621, 4242, CC, eck);
	tetra_tea(crypt_alg, eck, tetra_tea_iv(tn, fn, mn, HN), ks, TETRA_KS_BYTES);
}

static void crypt_res(void *ctx, const tetra_res_t *r)
{
	uint8_t c[TETRA_ESI_BYTES];

	(void)ctx;
	tetra_esi_key(KEY, c);
	if (!r->enc) {
		crypt.clear++;
	} else if (r->dec) {
		crypt.dec++;
		if (r->ssi != GROUP || r->usage_marker != MARKER || !r->alloc || r->timeslots != 4 || r->carrier != 3621 ||
		    r->pdu != TETRA_D_TX_GRANTED || r->call_id != 777 || r->party != TALKER)
			crypt.wrong++;
	} else {
		crypt.enc++;
		if (r->ssi != tetra_esi(c, GROUP) || r->alloc || r->pdu != TETRA_PDU_NONE)
			crypt.wrong++;
	}
}

static void crypt_slot(void *ctx, uint8_t um, const uint8_t slot[54], const uint8_t *sure, bool stolen)
{
	const tetra_dl_t *dl = &crypt_dl;
	uint8_t ks[TETRA_KS_BYTES];

	(void)ctx;
	(void)sure;
	if (!slot || um != MARKER)
		return;
	crypt.slots++;
	if (!dl->slot_ks) {
		crypt.ks_none++;
		return;
	}
	kss(dl->pend_tn, dl->pend_fn, dl->pend_mn, ks);
	crypt.ks_bad += memcmp(ks, dl->slot_ks, stolen ? 45 : 35) != 0;	// as far as the speech needs it
}

static void build_encrypted(void)
{
	uint8_t si[124] = { 0 }, mr[268] = { 0 }, enc[268], ks[TETRA_KS_BYTES], c[TETRA_ESI_BYTES];
	unsigned p, data_end;

	ntx = 0;
	bits_put(si, 0, 2, 2);
	bits_put(si, 4, 3621, 12);
	bits_put(si, 16, 4, 4);
	bits_put(si, 20, 3, 2);
	bits_put(si, 43, 0, 1);			// the hyperframe follows
	bits_put(si, 44, HN, 16);
	bits_put(si, 82, 4242, 14);
	bits_put(si, 112, 2, 12);		// air interface encryption

	tetra_esi_key(KEY, c);
	bits_put(mr, 4, 2, 2);			// encrypted, SCK-VN even
	bits_put(mr, 13, 6, 3);
	p = bits_put(mr, 16, tetra_esi(c, GROUP), 24);
	p = bits_put(mr, p, MARKER, 6);
	p = bits_put(mr, p, 0, 2);
	p = bits_put(mr, p, 1, 1);		// the channel allocation flag: encrypted from the next bit on
	p = bits_put(mr, p, 0, 2);
	p = bits_put(mr, p, 4, 4);
	p = bits_put(mr, p, 3, 2);
	p = bits_put(mr, p, 0, 2);
	p = bits_put(mr, p, 3621, 12);
	p = bits_put(mr, p, 0, 1);
	p = bits_put(mr, p, 1, 2);
	p = bits_put(mr, p, 2, 4);
	p = bits_put(mr, p, 2, 3);
	p = bits_put(mr, p, TETRA_D_TX_GRANTED, 5);
	p = bits_put(mr, p, 777, 14);
	p = bits_put(mr, p, 0, 5);
	p = bits_put(mr, p, 1, 1);
	p = bits_put(mr, p, 0, 1);
	p = bits_put(mr, p, 1, 1);
	p = bits_put(mr, p, 1, 2);
	p = data_end = bits_put(mr, p, TALKER, 24);
	if (p & 7u) {
		mr[2] = 1;
		mr[p++] = 1;
		while (p & 7u)
			p++;
	}
	bits_put(mr, 7, p / 8, 6);

	for (unsigned i = 0; i < BURSTS; i++) {
		unsigned tn = i % 4 + 1, fn = i / 4 % 18 + 1, mn = i / 72 + 1;

		if (tn == 1 && i % 8 == 0) {
			sync_burst(tn, fn, mn);
		} else if (tn == 2 && fn != 18) {
			normal_burst(NULL, NULL, NULL, 1u << 12 | MARKER << 6 | MARKER);
		} else if (tn == 3) {
			normal_burst(NULL, si, si, 0);
		} else {			// a new key stream for each timeslot
			memcpy(enc, mr, sizeof enc);
			kss(tn, fn, mn, ks);
			for (unsigned k = 49; k < data_end; k++)
				enc[k] ^= (ks[(k - 49) >> 3] >> (7u - ((k - 49) & 7u))) & 1u;
			normal_burst(enc, NULL, NULL, 1u << 12 | 1u << 6);
		}
	}
}

static void receive_encrypted(const tetra_key_t *key)
{
	tetra_dl_t *dl = &crypt_dl;

	memset(&crypt, 0, sizeof crypt);
	tetra_dl_init(dl, crypt_res, NULL);
	dl->on_slot = crypt_slot;
	dl->key = key;
	for (unsigned i = 0; i < ntx / 2; i++)
		tetra_dl_rx(dl, (uint8_t)(tx[2 * i] * 2 + tx[2 * i + 1]));
}

static void testEncrypted(void)
{
	static const tetra_tea_t algs[3] = { TETRA_TEA1, TETRA_TEA2, TETRA_TEA3 };
	tetra_key_t key, wrong;
	uint8_t other[TETRA_KEY_BYTES];

	for (unsigned a = 0; a < 3; a++) {
		crypt_alg = algs[a];
		build_encrypted();
		tetra_key_set(&key, crypt_alg, KEY);
		receive_encrypted(&key);
		CHECK(crypt_dl.hyper_ok && crypt_dl.hn == HN && crypt_dl.main_cn == 3621, "TEA%u: hyperframe %d %04X", a + 1,
		      crypt_dl.hyper_ok, crypt_dl.hn);
		// Before the first SYSINFO the hyperframe is not known: those stay encrypted
		CHECK(crypt.dec > 100 && crypt.enc <= 2 && !crypt.clear && !crypt.wrong && crypt_dl.decrypted == crypt.dec,
		      "TEA%u: %u decrypted, %u not, %u wrong", a + 1, crypt.dec, crypt.enc, crypt.wrong);
		CHECK(crypt.slots > 50 && !crypt.ks_bad && crypt.ks_none <= 1, "TEA%u: %u traffic slots, %u key streams wrong, %u none",
		      a + 1, crypt.slots, crypt.ks_bad, crypt.ks_none);
		receive_encrypted(NULL);
		CHECK(!crypt.dec && crypt.enc > 100 && !crypt.wrong && crypt.ks_none == crypt.slots && !crypt_dl.decrypted,
		      "TEA%u, no key: %u encrypted, %u wrong", a + 1, crypt.enc, crypt.wrong);
		CHECK(!crypt_dl.key_bad && !crypt_dl.key_wrong, "TEA%u: the key is right", a + 1);
		tetra_key_set(&wrong, algs[(a + 1) % 3], KEY);	// another cipher: soon seen to read nothing right
		receive_encrypted(&wrong);
		CHECK(crypt_dl.key_wrong && crypt.dec < 40 && crypt.enc > 80 && crypt.slots - crypt.ks_none < 25,
		      "TEA%u, the wrong cipher: %u decrypted, %u not, %u slots with a key stream", a + 1, crypt.dec, crypt.enc,
		      crypt.slots - crypt.ks_none);
	}
	memcpy(other, KEY, sizeof other);
	other[9] ^= 1;
	tetra_key_set(&key, crypt_alg, other);
	receive_encrypted(&key);
	CHECK(crypt_dl.key_wrong && crypt.dec < 40 && crypt.ks_bad + crypt.ks_none == crypt.slots,
	      "a key a bit off: %u decrypted, %u not", crypt.dec, crypt.enc);
	tetra_key_set(&key, TETRA_TEA_NONE, KEY);
	receive_encrypted(&key);
	CHECK(!crypt.dec && crypt.enc > 100, "no cipher: as without a key");
}

// A TM-SDU in two fragments, each encrypted with its own timeslot's key stream: MAC-RESOURCE, then MAC-END
static void testFragments(void)
{
	uint8_t si[124] = { 0 }, a[268] = { 0 }, e[268] = { 0 }, sdu[400], ks[TETRA_KS_BYTES], c[TETRA_ESI_BYTES];
	unsigned n = 0, len = 219 + 120, p;
	tetra_key_t key;

	crypt_alg = TETRA_TEA2;
	tetra_key_set(&key, crypt_alg, KEY);
	tetra_esi_key(KEY, c);
	for (unsigned i = 0; i < len; i++)
		sdu[i] = rnd() & 1u;
	bits_put(sdu, 0, 2, 4);			// BL-UDATA, CMCE, D-TX-GRANTED: as a TM-SDU looks
	bits_put(sdu, 4, 2, 3);
	bits_put(sdu, 7, TETRA_D_TX_GRANTED, 5);
	bits_put(si, 0, 2, 2);
	bits_put(si, 4, 3621, 12);
	bits_put(si, 16, 4, 4);
	bits_put(si, 20, 3, 2);
	bits_put(si, 44, HN, 16);
	bits_put(si, 82, 4242, 14);
	bits_put(a, 4, 2, 2);
	bits_put(a, 7, 63, 6);			// a first fragment: to the end of the block
	bits_put(a, 13, 6, 3);
	p = bits_put(a, 16, tetra_esi(c, GROUP), 24);
	p = bits_put(a, p, MARKER, 6);
	p = bits_put(a, p, 0, 3);		// no power control, slot granting or channel allocation
	bits_put(e, 0, 1, 2);			// MAC-END
	bits_put(e, 2, 1, 1);
	bits_put(e, 3, 1, 1);			// with fill bits
	bits_put(e, 5, (13 + 120 + 8) / 8, 6);
	e[13 + 120] = 1;
	ntx = 0;
	for (unsigned i = 0; i < 16; i++) {
		unsigned tn = i % 4 + 1, fn = i / 4 + 1;

		if (i == 0) {
			sync_burst(tn, fn, 1);
		} else if (tn == 3) {
			normal_burst(NULL, si, si, 0);
		} else if (tn == 4 && (fn == 3 || fn == 4)) {
			uint8_t *b = fn == 3 ? a : e;
			unsigned at = fn == 3 ? p : 13, from = fn == 3 ? 0 : 219, k = 0;

			kss(tn, fn, 1, ks);
			for (unsigned j = from; j < (fn == 3 ? 219 : len); j++, k++)
				b[at + k] = sdu[j] ^ ((ks[k >> 3] >> (7u - (k & 7u))) & 1u);
			normal_burst(b, NULL, NULL, 0);
			n++;
		} else {
			normal_burst(NULL, NULL, NULL, 1u << 12 | MARKER << 6);
		}
	}
	memset(&crypt, 0, sizeof crypt);
	tetra_dl_init(&crypt_dl, crypt_res, NULL);
	crypt_dl.key = &key;
	for (unsigned i = 0; i < ntx / 2; i++)
		tetra_dl_rx(&crypt_dl, (uint8_t)(tx[2 * i] * 2 + tx[2 * i + 1]));
	bool same = crypt_dl.frag_len == len;
	for (unsigned i = 0; same && i < len; i++)
		same = tetra_get(crypt_dl.frag, i) == sdu[i];
	CHECK(n == 2 && same && crypt_dl.decrypted == 1 && !crypt_dl.key_wrong, "fragments: %u bits of %u, %s", crypt_dl.frag_len,
	      len, same ? "the same" : "not the same");
}

// A cell names a few neighbors each broadcast: they add up, the latest first, until another cell
static void neighbors_kept(void)
{
	static tetra_dl_t d;
	tetra_nb_t nb[TETRA_NB_PDU] = { { .carrier = 10 }, { .carrier = 11 }, { .carrier = 12 } };
	bool order = true;

	tetra_dl_init(&d, NULL, NULL);
	tetra_dl_neighbors(&d, nb, 3);
	nb[0].carrier = 13;
	nb[1].carrier = 11;
	nb[1].la = 5;
	tetra_dl_neighbors(&d, nb, 2);
	CHECK(d.nb_n == 4 && d.nb[0].carrier == 13 && d.nb[1].carrier == 11 && d.nb[1].la == 5 && d.nb[2].carrier == 10 &&
	      d.nb[3].carrier == 12, "named now first, then the others once: %u", d.nb_n);
	for (unsigned k = 0; k < 4; k++) {
		for (unsigned i = 0; i < TETRA_NB_PDU; i++)
			nb[i].carrier = (uint16_t)(100 + k * TETRA_NB_PDU + i);
		tetra_dl_neighbors(&d, nb, TETRA_NB_PDU);
	}
	for (unsigned i = 0; i < TETRA_NB_PDU; i++)
		order = order && d.nb[i].carrier == 100 + 3 * TETRA_NB_PDU + i;
	CHECK(d.nb_n == TETRA_NB_MAX && order && d.nb[TETRA_NB_PDU].carrier == 100 + 2 * TETRA_NB_PDU,
	      "full: the oldest dropped: %u", d.nb_n);
	tetra_dl_retune(&d, true);
	CHECK(d.nb_n == TETRA_NB_MAX, "another carrier of the cell keeps them");
	tetra_dl_retune(&d, false);
	CHECK(d.nb_n == 0, "another cell starts again");
}

int main(void)
{
	static tetra_fm_t fm;
	static const int16_t eq[1] = { 16384 };

	CHECK(!tetra_fm_open(&fm, 8000, 500, NULL, 0), "8 kHz can't carry 18000 symbols/s");
	CHECK(!tetra_fm_open(&fm, 32000, 0, NULL, 0), "no scale");
	CHECK(!tetra_fm_open(&fm, 32000, 500, eq, TETRA_FM_EQ_MAX + 1), "too many taps");
	neighbors_kept();
	build();
	receive(500, 0, 0, true);
	receive(500, 1500, 0, true);
	receive(500, -1500, 0, true);
	receive(500, 2000, 0, true);	// the search finds it there, the tracking has no time to
	receive(460, 0, 0, true);	// the scale 8 % low, and high
	receive(540, 0, 0, true);
	receive(500, 0, 60, false);	// mostly noise: nothing made up
	testNoiseBlocks();
	testLookalikes();
	testSure();
	testUnseen();
	testCoast();
	testFill();
	testEncrypted();
	testFragments();
	printf("tetraTest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
