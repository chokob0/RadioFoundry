// SPDX-License-Identifier: GPL-3.0-or-later
// The TETRA follower (core/tetra/tetra_follow.c) against made-up cells: what tetra_dl would report is written here
#include <stdio.h>
#include <string.h>
#include "tetra/tetra_follow.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define BAND	400000000u
#define HZ(c)	(BAND + (c) * 25000u)
enum { A = 3000, A2 = 3010, B = 3100, C = 3200 };	// two cells with a traffic carrier, and a third

static tetra_dl_t dl;
static tetra_follow_t f;
static uint32_t now, tuned, tunes;
static int16_t level[4000];		// by carrier number, 0: nothing there
static unsigned bad_share;		// of the serving cell's blocks, percent
static unsigned bad_only;		// the carrier bad_share is on (0: any)
static uint64_t on_air[4000];		// usage markers on a carrier

static void tune(void *ctx, uint32_t hz)
{
	(void)ctx;
	tuned = hz;
	tunes++;
}

static void run(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 20) {
		unsigned c = (tuned - BAND) / 25000u;
		bool main_c = c == A || c == B || c == C;

		now += 20;
		if (level[c] && now - f.since > 60) {
			dl.bursts++;
			dl.um_seen[0] |= (uint32_t)on_air[c];
			dl.um_seen[1] |= (uint32_t)(on_air[c] >> 32);
			if (now / 20 * 37 % 100 < bad_share && (!bad_only || c == bad_only))	// spread evenly
				dl.crc_bad++;
			else
				dl.crc_good++;
			if (now - f.since > 600) {
				dl.valid = true;
				dl.band = 4;
				dl.main_hz = main_c ? tuned : HZ(A);
				dl.sysinfo = true;
				dl.nb_n = 2;
				dl.nb[0].carrier = c == A || c == A2 ? B : A;
				dl.nb[1].carrier = c == C ? B : C;
			}
		}
		tetra_follow_tick(&f, now, level[c] ? level[c] : -125);
	}
}

static void call(uint32_t ssi, uint8_t um, uint16_t carrier, uint8_t pdu, uint8_t service, uint32_t party)
{
	tetra_res_t r = { .ssi = ssi, .usage_marker = um, .addr_type = 6, .alloc = carrier != 0, .carrier = carrier,
			  .timeslots = 4, .pdu = pdu, .service = service, .party = party };

	tetra_follow_res(&f, &r);
}

#define GROUP_VOICE	0x04	// point to multipoint speech, clear

static void start(void)
{
	memset(level, 0, sizeof level);
	memset(on_air, 0, sizeof on_air);
	bad_share = bad_only = 0;
	level[A] = -80;
	level[A2] = -80;
	tetra_follow_init(&f, &dl, tune, NULL);
	tetra_dl_init(&dl, tetra_follow_res, &f);
	tetra_follow_start(&f, HZ(A), now);
	run(2000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz == HZ(A), "state %d", f.state);
}

static void testGroups(void)
{
	static const uint32_t two[2] = { 100, 200 };

	start();
	call(300, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	on_air[A] = 1ull << 10;
	run(200);
	CHECK(f.play_um == 10 && tetra_follow_playing(&f)->ssi == 300 && tetra_follow_playing(&f)->party == 9, "no filter: hears it");
	tetra_follow_groups(&f, two, 2);
	run(100);
	CHECK(f.play_um == 0, "not one of the groups");
	call(200, 40, A, TETRA_D_SETUP, GROUP_VOICE, 8);
	on_air[A] |= 1ull << 40;
	run(100);
	CHECK(f.play_um == 40, "its group plays: %u", f.play_um);
	call(100, 11, A, TETRA_D_SETUP, GROUP_VOICE, 7);
	on_air[A] |= 1ull << 11;
	run(1000);
	CHECK(f.play_um == 40, "a call being heard is not cut by another");
	on_air[A] &= ~(1ull << 40);
	run(1000);
	CHECK(f.play_um == 0, "its place is kept a moment");
	run(400);
	CHECK(f.play_um == 11, "then the other");
	// The marker goes to a group that isn't wanted
	call(300, 11, A, TETRA_D_SETUP, GROUP_VOICE, 7);
	run(40);
	CHECK(f.play_um == 0, "a marker given again");
	tetra_follow_groups(&f, NULL, 0);
	on_air[A] = 1ull << 12 | 1ull << 13 | 1ull << 14;
	call(500, 12, A, TETRA_D_SETUP, GROUP_VOICE | 0x10, 1);
	call(501, 13, A, TETRA_D_SETUP, 0x00, 1);
	call(502, 14, A, TETRA_D_SETUP, GROUP_VOICE | 0x20, 1);
	run(4000);
	CHECK(f.play_um == 0, "encrypted, individual and data calls aren't played: %u", f.play_um);
}

static void testFollow(void)
{
	static const uint32_t one[1] = { 100 };

	start();
	tetra_follow_groups(&f, one, 1);
	on_air[A2] = 1ull << 20 | 1ull << 21;
	call(300, 21, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(100);
	CHECK(tuned == HZ(A), "stays for another group");
	call(100, 20, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	CHECK(tuned == HZ(A2) && f.state == TETRA_FOLLOWING, "goes to the call's carrier");
	run(400);
	CHECK(f.play_um == 20, "plays it before the time is known");
	run(20000);
	CHECK(f.state == TETRA_FOLLOWING, "stays");
	on_air[A2] = 1ull << 21;
	run(3500);
	CHECK(f.state == TETRA_CAMPED && tuned == HZ(A) && f.play_um == 0, "back when it ends");
	call(100, 20, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	CHECK(tuned == HZ(A), "not again at once");
	run(8000);
	on_air[A2] |= 1ull << 20;
	call(100, 20, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	CHECK(tuned == HZ(A2), "later, yes");
	run(400);
	tetra_follow_groups(&f, (const uint32_t[]){ 777 }, 1);
	CHECK(tuned == HZ(A), "the filter changed: back");
	// Encrypted over the air: no allocation to read, nothing to follow
	tetra_follow_groups(&f, NULL, 0);
	{
		tetra_res_t r = { .ssi = 100, .usage_marker = 22, .addr_type = 6, .enc = 2, .pdu = TETRA_PDU_NONE };

		on_air[A] = 1ull << 22;
		tetra_follow_res(&f, &r);
		run(400);
		CHECK(f.play_um == 0 && tuned == HZ(A), "air interface encryption: shown only");
		r = (tetra_res_t){ .ssi = 101, .usage_marker = 23, .addr_type = 6, .enc = 2, .dec = true, .pdu = TETRA_PDU_NONE };
		on_air[A] = 1ull << 23;
		tetra_follow_res(&f, &r);
		run(400);
		CHECK(f.play_um == 23 && tuned == HZ(A), "decrypted with the key: heard");
	}
}

static void testRoam(void)
{
	uint32_t t;

	start();
	level[B] = -84;
	level[C] = -70;
	t = tunes;
	run(60000);
	CHECK(tunes == t && f.cell_hz == HZ(A), "a good cell is left alone");
	run(130000);
	CHECK(f.cell_hz == HZ(C), "a clearly better one is found in time");
	// Back to A, now weak; B only a little better: stays
	level[C] = 0;
	level[A] = -100;
	level[B] = -97;
	run(12000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz != HZ(C), "the cell is gone: a neighbor");
	start();
	level[B] = -78;
	bad_share = 20;
	run(40000);
	CHECK(f.cell_hz == HZ(A), "2 dB better: stays");
	level[B] = -70;
	run(25000);
	CHECK(f.cell_hz == HZ(B), "weak and 10 dB better: moves");
	// The network asks for more
	start();
	level[B] = -70;
	bad_share = 20;
	dl.resel = 0x0007;
	run(40000);
	CHECK(f.cell_hz == HZ(A), "14 dB of hysteresis from the network");
	dl.resel = 0x0004;
	run(25000);
	CHECK(f.cell_hz == HZ(B), "8 dB");
	// Weak and poor, the neighbors weaker still: measured ever less often
	start();
	level[A] = -95;
	level[B] = -100;
	bad_share = 40;
	{
		uint16_t m0 = f.measures;

		run(600000);
		CHECK(f.cell_hz == HZ(A) && f.measures - m0 >= 5 && f.measures - m0 <= 9,
		      "%u measurements in 10 minutes, none useful", f.measures - m0);
		m0 = f.measures;
		for (unsigned i = 0; i < 300; i++) {	// swinging 12 dB second by second, as indoors
			level[A] = i & 1u ? -107 : -95;
			run(1000);
		}
		CHECK(f.measures - m0 <= 3, "%u measurements in 5 minutes of a swinging level", f.measures - m0);
		level[A] = -115;		// much weaker now: at once again
		m0 = f.measures;
		run(45000);
		CHECK(f.measures > m0, "the cell fell: measured again");
	}
	// A call in a cell that still decodes isn't interrupted
	start();
	level[B] = -60;
	on_air[A] = 1ull << 10;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	bad_share = 20;
	t = tunes;
	run(60000);
	CHECK(tunes == t && f.play_um == 10, "measured during a call");
	// Its pauses between turns, a third of the blocks bad: still the call's
	bad_share = 40;
	for (unsigned i = 0; i < 6; i++) {
		on_air[A] = 1ull << 10;
		call(100, 10, A, TETRA_D_TX_GRANTED, GROUP_VOICE, 9 + i);	// each turn is granted
		run(4000);
		on_air[A] = 0;
		run(6000);
	}
	CHECK(tunes == t, "measured between turns: %u tunes", (unsigned)(tunes - t));
	run(15000);
	CHECK(tunes > t, "the call over, a poor cell is measured");
	// The cell being lost during a call: measured
	start();
	level[B] = -60;
	on_air[A] = 1ull << 10;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	bad_share = 87;
	t = tunes;
	run(15000);
	CHECK(tunes == t, "13 %% of the blocks good: the call goes on");
	bad_share = 100;
	run(15000);
	CHECK(tunes > t, "a call in a cell being lost: measured");
	start();
	level[B] = -60;
	bad_share = 20;
	run(1000);
	t = tunes;
	f.roam = false;
	on_air[A] = 0;
	run(200000);
	CHECK(tunes == t, "roaming off");
}

// Speech fed as tetra_rx would: frames a second, a share of them bad
static void speak(uint32_t ms, unsigned bad_pct)
{
	for (uint32_t t = 0; t < ms; t += 100) {
		tetra_follow_speech(&f, 4, bad_pct >= 75 ? 4 : bad_pct >= 50 ? 2 : bad_pct >= 25 ? 1 : 0);
		run(100);
	}
}

static void testInCall(void)
{
	uint32_t t;

	// The knob in a call on a traffic carrier: measured, back on the call when no neighbor is better
	start();
	level[B] = -90;
	level[C] = -95;
	on_air[A2] = 1ull << 20;
	call(100, 20, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(400);
	CHECK(f.state == TETRA_FOLLOWING && f.play_um == 20, "following the call");
	t = tunes;
	CHECK(tetra_follow_reselect(&f), "neighbors to measure");
	run(600);
	CHECK(tunes - t >= 3 && f.asked == 1, "measured: %u tunes", (unsigned)(tunes - t));
	CHECK(f.state == TETRA_FOLLOWING && tuned == HZ(A2) && f.cell_hz == HZ(A), "back on the call's carrier");
	run(400);
	CHECK(f.play_um == 20, "the call plays on");
	// A neighbor better by the fast margin: moves, even in the call
	level[B] = -70;
	CHECK(tetra_follow_reselect(&f), "asked again");
	run(2000);
	CHECK(f.cell_hz == HZ(B) && f.state == TETRA_CAMPED, "moved to the better cell: %u", (unsigned)f.cell_hz);

	// Bad speech in a call on the main carrier (its blocks still decode): measured after a few seconds
	start();
	level[B] = -60;
	on_air[A] = 1ull << 10;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(200);
	t = tunes;
	speak(20000, 0);
	CHECK(tunes == t && f.play_um == 10, "good speech: never measured");
	speak(1500, 50);
	CHECK(tunes == t, "a second and a half of bad speech: not yet");
	speak(4000, 50);
	CHECK(f.speech_asked == 1 && f.cell_hz == HZ(B), "seconds of bad speech: to the better cell (%u)",
	      (unsigned)f.speech_asked);
	// No better one: measured ever less often, the call heard meanwhile
	start();
	level[B] = -84;
	on_air[A] = 1ull << 10;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(200);
	speak(120000, 50);
	CHECK(f.cell_hz == HZ(A) && f.speech_asked >= 3 && f.speech_asked <= 6 && f.play_um == 10,
	      "%u measurements in 2 minutes of bad speech", (unsigned)f.speech_asked);
	// Roaming off: the knob does nothing
	f.roam = false;
	CHECK(!tetra_follow_reselect(&f), "roaming off: refused");
}

// Interference in a call: the carrier still strong, nothing decoded. The neighbors are measured within seconds and,
// the cell gone for good, the strongest of them tried first (the network names B first)
static void testFailing(void)
{
	uint32_t t, m;

	start();
	level[B] = -95;
	level[C] = -90;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	on_air[A] = 1ull << 10;
	run(5000);
	CHECK(f.play_um == 10 && f.cell_hz == HZ(A), "in a call on A");
	m = f.measures;
	bad_only = A;
	bad_share = 100;
	for (t = 0; t < 15000 && f.cell_hz == HZ(A); t += 100)
		run(100);
	CHECK(f.measures > m, "measured while it failed: %u", (unsigned)(f.measures - m));
	CHECK(f.cell_hz == HZ(C) && t < 10000, "then the strongest neighbor, C, in %u ms", t);
}

static void testLost(void)
{
	start();
	memset(level, 0, sizeof level);
	run(30000);
	CHECK(f.state == TETRA_LOST && f.play_um == 0, "nothing left: state %d", f.state);
	// Started on a traffic carrier: the main one is where the calls are
	level[A] = level[A2] = -80;
	tetra_follow_start(&f, HZ(A2), now);
	run(3000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz == HZ(A), "to the main carrier");
	level[A] = 0;
	tetra_follow_start(&f, HZ(A2), now);
	run(20000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz == HZ(A2), "the main one can't be heard: stays");
	level[A] = -80;
	run(70000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz == HZ(A), "back on the main one when it can be heard again");
}

static void setup(uint32_t ssi, uint8_t service, uint32_t party)	// an announcement, no channel yet
{
	tetra_res_t r = { .ssi = ssi, .addr_type = 1, .pdu = TETRA_D_SETUP, .service = service, .party = party };

	tetra_follow_res(&f, &r);
}

static bool hears(uint32_t ssi, uint8_t um, uint8_t pdu, uint8_t service, uint32_t party)
{
	call(ssi, um, 0, pdu, service, party);
	on_air[A] = 1ull << um;
	run(200);
	const tetra_call_t *c = tetra_follow_playing(&f);
	bool yes = c && c->ssi == ssi;

	on_air[A] = 0;
	run(4000);
	return yes;
}

static void testPrivate(void)
{
	const uint32_t group = 100;

	start();
	run(1000);
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0, 5002), "private: off at first");
	setup(5001, 0, 5002);
	CHECK(!hears(5001, 21, 0, 0, 0), "announced as private, then a channel: not taken for a group");
	setup(100, GROUP_VOICE | 0x10, 5002);
	CHECK(!hears(100, 21, 0, 0, 0), "announced as encrypted");
	tetra_follow_private(&f, true);
	CHECK(hears(5001, 20, TETRA_D_SETUP, 0, 5002), "every group: every private call");
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0x10, 5002), "never an encrypted one");
	tetra_follow_groups(&f, &group, 1);
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0, 5002), "with groups: not of strangers");
	hears(200, 22, TETRA_D_SETUP, GROUP_VOICE, 5001);
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0, 5002), "who talked in another group is a stranger");
	CHECK(hears(100, 22, TETRA_D_SETUP, GROUP_VOICE, 5002), "the group");
	CHECK(hears(5001, 20, TETRA_D_SETUP, 0, 5002), "its member calls");
	CHECK(hears(5002, 20, TETRA_D_SETUP, 0, 5003), "its member is called");
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0, 5003), "the other one didn't become one");
	tetra_follow_private(&f, false);
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0, 5002), "off again");
}

int main(void)
{
	testPrivate();
	testGroups();
	testFollow();
	testRoam();
	testFailing();
	testInCall();
	testLost();
	printf("tetraFollowTest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
