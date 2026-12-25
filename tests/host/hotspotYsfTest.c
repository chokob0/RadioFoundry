// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Host test of the YSF hotspot engine (core/hotspot/hotspotYsf.c, docs/spec/mmdvm-protocol.md 2.15): the queue of the
// host's frames, when it keys, what goes on air in what order and how a transmission ends, and what goes up to the
// host of the frames heard, against a fake radio core. The test plays both sides: the host link task and whoever
// pulls the frames on air or hands in those received. The RSSI bytes are hotspot.c's own.
#include <stdio.h>
#include <string.h>
#include "hotspot/hotspotYsf.h"
#include "hotspot/mmdvm.h"
#include "ysf_shim.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// ---- The fake radio core ----

static bool ready;
static int keys, aborts;

static bool fake_ready(void)
{
	return ready;
}

static void fake_key(void)
{
	keys++;
}

static void fake_abort(void)
{
	aborts++;
}

static int16_t fake_rssi(void)
{
	return 0;		// no reading
}

static const hotspot_radio_ops_t ops = {
	.ysf_ready = fake_ready,
	.ysf_key = fake_key,
	.ysf_abort = fake_abort,
	.rssi_dbm = fake_rssi,
};

// What went up to the host since start(), the first SENT_MAX kept
#define SENT_MAX	16
static struct {
	uint8_t command, len;
	uint8_t payload[YSF_FRAME_BYTES + 3];
} ups[SENT_MAX];
static unsigned nups;

static void fake_send(uint8_t command, const uint8_t *payload, uint8_t len)
{
	if (nups < SENT_MAX) {
		ups[nups].command = command;
		ups[nups].len = len;
		if (len && len <= sizeof(ups[0].payload))
			memcpy(ups[nups].payload, payload, len);
	}
	nups++;
}

static hotspot_ysf_mem_t queues;

static void start(void)
{
	ready = true;
	keys = aborts = 0;
	nups = 0;
	// The frequency the RSSI bytes' scale depends on; the DMR hotspot isn't started
	hotspot_init(NULL, fake_send);
	hotspot_set_radio(&ops);
	hotspot_set_freq(438550000, 438550000, 255);
	hotspot_ysf_init(&ops, fake_send);
	hotspot_ysf_give(&queues);	// as the radio task does when it opens the session
	hotspot_ysf_begin();
}

static hotspot_ysf_stats_t stats(void)
{
	hotspot_ysf_stats_t s;

	hotspot_ysf_get_stats(&s);
	return s;
}

// ---- Frames ----

// A frame with the given FI; n makes each one differ from the next
static void make(uint8_t frame[YSF_FRAME_BYTES], uint8_t fi, unsigned n)
{
	ysf_fich_t f = { .fi = fi, .ft = YSF_FT_DN, .dt = YSF_DT_VD2 };

	for (unsigned i = 0; i < YSF_FRAME_BYTES; i++)
		frame[i] = (uint8_t)(n * 31 + i);
	ysf_frame_begin(frame);
	ysf_fich_put(frame, &f);
}

static uint8_t feed(uint8_t fi, unsigned n, uint32_t now_ms)
{
	uint8_t frame[YSF_FRAME_BYTES];

	make(frame, fi, n);
	return hotspot_ysf_net_frame(frame, now_ms);
}

static hs_ysf_tx_t pull(uint8_t frame[YSF_FRAME_BYTES])
{
	return hotspot_ysf_air_tx_next(frame);
}

static hs_ysf_tx_t next(void)
{
	uint8_t frame[YSF_FRAME_BYTES];

	return pull(frame);
}

// The next thing on air is exactly the frame make(fi, n) gives
static bool next_is(uint8_t fi, unsigned n)
{
	uint8_t got[YSF_FRAME_BYTES], want[YSF_FRAME_BYTES];

	make(want, fi, n);
	return pull(got) == HS_YSF_TX_FRAME && !memcmp(got, want, sizeof(want));
}

static bool next_is_idle(void)
{
	uint8_t got[YSF_FRAME_BYTES];

	memset(got, 0, sizeof(got));
	if (pull(got) != HS_YSF_TX_IDLE)
		return false;
	for (unsigned i = 0; i < YSF_FRAME_BYTES; i++)
		if (got[i] != 0x77)
			return false;
	return true;
}

// ---- Tests ----

static void test_space_idle(void)
{
	start();
	CHECK(hotspot_ysf_space() == 14);
	ready = false;
	CHECK(hotspot_ysf_space() == 0);
}

static void test_key_at_three(void)
{
	start();
	CHECK(feed(YSF_FI_COMMS, 1, 0) == 0);
	CHECK(feed(YSF_FI_COMMS, 2, 0) == 0);
	hotspot_ysf_poll(0);
	CHECK(keys == 0);
	feed(YSF_FI_COMMS, 3, 0);
	hotspot_ysf_poll(0);
	hotspot_ysf_poll(1);
	CHECK(keys == 1);
	CHECK(stats().tx_keys == 1);
}

static void test_not_ready(void)
{
	start();
	ready = false;
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	CHECK(keys == 0);
	ready = true;
	hotspot_ysf_poll(1);
	CHECK(keys == 1);
}

static void test_key_on_terminator(void)
{
	start();
	feed(YSF_FI_HEADER, 0, 0);
	feed(YSF_FI_TERM, 1, 0);
	hotspot_ysf_poll(0);
	CHECK(keys == 1);
	CHECK(stats().net_calls == 1);
	CHECK(stats().net_frames == 2);
}

static void test_tx_sequence(void)
{
	start();
	feed(YSF_FI_HEADER, 0, 0);
	feed(YSF_FI_COMMS, 1, 0);
	feed(YSF_FI_COMMS, 2, 0);
	hotspot_ysf_poll(0);
	CHECK(keys == 1);
	CHECK(next_is_idle());		// the preamble
	// 22 frames don't fit the queue at once: the rest arrives as the first go out
	CHECK(next_is(YSF_FI_HEADER, 0));
	for (unsigned i = 3; i <= 20; i++) {
		CHECK(feed(YSF_FI_COMMS, i, 0) == 0);
		CHECK(next_is(YSF_FI_COMMS, i - 2));
	}
	CHECK(feed(YSF_FI_TERM, 21, 0) == 0);
	CHECK(next_is(YSF_FI_COMMS, 19));
	CHECK(next_is(YSF_FI_COMMS, 20));
	CHECK(next_is(YSF_FI_TERM, 21));
	CHECK(next() == HS_YSF_TX_END);
	CHECK(next() == HS_YSF_TX_END);
	CHECK(stats().tx_gaps == 0);
}

static void test_inflight_margin(void)
{
	start();
	CHECK(hotspot_ysf_space() == 14);
	for (unsigned i = 0; i < 16; i++)
		CHECK(feed(YSF_FI_COMMS, i, 0) == 0);
	CHECK(hotspot_ysf_space() == 0);
	CHECK(feed(YSF_FI_COMMS, 16, 0) == MMDVM_NAK_FULL);
	CHECK(feed(YSF_FI_COMMS, 17, 0) == MMDVM_NAK_FULL);
	CHECK(hotspot_ysf_tx_overflow());
	CHECK(!hotspot_ysf_tx_overflow());
	CHECK(stats().net_full == 2);
}

static void test_gap_fill(void)
{
	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	CHECK(next_is_idle());
	for (unsigned i = 0; i < 3; i++)
		CHECK(next_is(YSF_FI_COMMS, i));
	for (unsigned i = 0; i < 9; i++)
		CHECK(next_is_idle());
	CHECK(next() == HS_YSF_TX_END);
	CHECK(stats().tx_gaps == 1);

	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	CHECK(next_is_idle());
	for (unsigned i = 0; i < 3; i++)
		CHECK(next_is(YSF_FI_COMMS, i));
	for (unsigned i = 0; i < 5; i++)
		CHECK(next_is_idle());
	feed(YSF_FI_COMMS, 3, 0);
	CHECK(next_is(YSF_FI_COMMS, 3));
	CHECK(stats().tx_gaps == 1);	// a gap the transmission rode out counts too
	for (unsigned i = 0; i < 9; i++)
		CHECK(next_is_idle());
	CHECK(next() == HS_YSF_TX_END);
	CHECK(stats().tx_gaps == 2);
}

static void test_back_to_back(void)
{
	start();
	feed(YSF_FI_HEADER, 0, 0);
	for (unsigned i = 1; i <= 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	feed(YSF_FI_TERM, 4, 0);
	feed(YSF_FI_HEADER, 5, 0);
	hotspot_ysf_poll(0);
	CHECK(keys == 1);
	CHECK(next_is_idle());
	CHECK(next_is(YSF_FI_HEADER, 0));
	for (unsigned i = 1; i <= 3; i++)
		CHECK(next_is(YSF_FI_COMMS, i));
	CHECK(next_is(YSF_FI_TERM, 4));
	CHECK(next() == HS_YSF_TX_END);
	hotspot_ysf_air_tx_done(true);
	hotspot_ysf_poll(1);
	CHECK(keys == 2);
	CHECK(next_is_idle());
	CHECK(next_is(YSF_FI_HEADER, 5));
	CHECK(stats().net_calls == 2);
}

static void test_stall_late_entry(void)
{
	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	CHECK(next_is_idle());
	for (unsigned i = 0; i < 3; i++)
		CHECK(next_is(YSF_FI_COMMS, i));
	for (unsigned i = 0; i < 9; i++)
		CHECK(next_is_idle());
	CHECK(next() == HS_YSF_TX_END);
	hotspot_ysf_air_tx_done(true);
	hotspot_ysf_poll(1000);
	for (unsigned i = 3; i < 6; i++)
		feed(YSF_FI_COMMS, i, 1100);
	hotspot_ysf_poll(1100);
	CHECK(keys == 2);
	CHECK(next_is_idle());
	CHECK(next_is(YSF_FI_COMMS, 3));
}

static void test_timeout(void)
{
	unsigned n = 0, sent = 0;

	start();
	for (; n < 3; n++)
		feed(YSF_FI_COMMS, n, 0);
	hotspot_ysf_poll(0);
	CHECK(next_is_idle());
	for (; sent < 1800; sent++, n++) {
		if (n < 1801)
			feed(YSF_FI_COMMS, n, 0);
		CHECK(next() == HS_YSF_TX_FRAME);
	}
	CHECK(next() == HS_YSF_TX_END);
	CHECK(next() == HS_YSF_TX_END);
	CHECK(stats().tx_timeouts == 1);
	hotspot_ysf_air_tx_done(true);
	hotspot_ysf_poll(1);
	CHECK(!hotspot_ysf_transmitting());	// the frame left in the queue went with the transmission
	CHECK(feed(YSF_FI_COMMS, 2000, 2) == 0);
	CHECK(feed(YSF_FI_TERM, 2001, 2) == 0);
	CHECK(!hotspot_ysf_transmitting());
	feed(YSF_FI_HEADER, 3000, 3);
	CHECK(hotspot_ysf_transmitting());
	for (unsigned i = 1; i < 3; i++)
		feed(YSF_FI_COMMS, 3000 + i, 3);
	hotspot_ysf_poll(3);
	CHECK(keys == 2);
	CHECK(next_is_idle());
	CHECK(next_is(YSF_FI_HEADER, 3000));
}

static void test_stale(void)
{
	start();
	feed(YSF_FI_COMMS, 0, 0);
	feed(YSF_FI_COMMS, 1, 0);
	hotspot_ysf_poll(999);
	CHECK(hotspot_ysf_transmitting());
	CHECK(hotspot_ysf_space() == 12);
	hotspot_ysf_poll(1000);
	CHECK(!hotspot_ysf_transmitting());
	CHECK(hotspot_ysf_space() == 14);
	CHECK(stats().stale_drops == 2);
	CHECK(keys == 0);
}

static void test_abort_before_prime(void)
{
	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	CHECK(keys == 1);
	hotspot_ysf_idle();
	CHECK(aborts == 1);
	CHECK(next() == HS_YSF_TX_END);
	CHECK(hotspot_ysf_transmitting());
	hotspot_ysf_air_tx_done(false);
	hotspot_ysf_poll(1);
	CHECK(!hotspot_ysf_transmitting());
	CHECK(hotspot_ysf_space() == 14);
	CHECK(keys == 1);
	CHECK(stats().tx_refused == 0);
}

// Frames that arrive after the abort are a new call's: the old transmission's end leaves them
static void test_abort_keeps_new_frames(void)
{
	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	hotspot_ysf_retune();
	for (unsigned i = 10; i < 13; i++)
		feed(YSF_FI_COMMS, i, 1);
	hotspot_ysf_air_tx_done(false);
	hotspot_ysf_poll(2);
	CHECK(keys == 2);
	CHECK(next_is_idle());
	CHECK(next_is(YSF_FI_COMMS, 10));
}

static void test_session_end(void)
{
	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	hotspot_ysf_end(false);
	CHECK(aborts == 1);
	CHECK(next() == HS_YSF_TX_END);
	// A new session before the radio has answered: no second key until it does
	hotspot_ysf_begin();
	for (unsigned i = 3; i < 6; i++)
		feed(YSF_FI_COMMS, i, 1);
	hotspot_ysf_poll(1);
	CHECK(keys == 1);
	hotspot_ysf_air_tx_done(false);
	hotspot_ysf_poll(2);
	CHECK(keys == 2);
	CHECK(next_is_idle());
	CHECK(next_is(YSF_FI_COMMS, 3));
}

static void test_refused(void)
{
	start();
	feed(YSF_FI_HEADER, 0, 0);
	feed(YSF_FI_COMMS, 1, 0);
	feed(YSF_FI_TERM, 2, 0);
	feed(YSF_FI_HEADER, 3, 0);
	hotspot_ysf_poll(0);
	hotspot_ysf_air_tx_done(false);
	hotspot_ysf_poll(1);
	CHECK(stats().tx_refused == 1);
	CHECK(keys == 1);
	CHECK(hotspot_ysf_space() == 13);	// the next call's header is still there
	feed(YSF_FI_COMMS, 4, 1);
	feed(YSF_FI_COMMS, 5, 1);
	hotspot_ysf_poll(1);
	CHECK(keys == 2);
	CHECK(next_is_idle());
	CHECK(next_is(YSF_FI_HEADER, 3));
}

// Refused before the terminator has arrived: the rest of that call is dropped as it comes in
static void test_refused_mid_call(void)
{
	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	hotspot_ysf_air_tx_done(false);
	hotspot_ysf_poll(1);
	CHECK(!hotspot_ysf_transmitting());
	CHECK(feed(YSF_FI_COMMS, 3, 2) == 0);
	CHECK(feed(YSF_FI_TERM, 4, 2) == 0);
	CHECK(!hotspot_ysf_transmitting());
	feed(YSF_FI_HEADER, 5, 3);
	CHECK(hotspot_ysf_transmitting());
}

// The dropped call's terminator is lost: the next call's header ends the drop and is that call's start
static void next_call_keys(void)
{
	feed(YSF_FI_HEADER, 3000, 10);
	feed(YSF_FI_COMMS, 3001, 10);
	feed(YSF_FI_COMMS, 3002, 10);
	CHECK(hotspot_ysf_space() == 11);
	hotspot_ysf_poll(10);
	CHECK(keys == 2);
	CHECK(next_is_idle());
	CHECK(next_is(YSF_FI_HEADER, 3000));
	CHECK(next_is(YSF_FI_COMMS, 3001));
	CHECK(next_is(YSF_FI_COMMS, 3002));
}

static void test_timeout_lost_terminator(void)
{
	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	CHECK(next_is_idle());
	for (unsigned i = 0; i < 1800; i++) {
		if (i + 3 < 1800)
			feed(YSF_FI_COMMS, i + 3, 0);
		CHECK(next() == HS_YSF_TX_FRAME);
	}
	CHECK(next() == HS_YSF_TX_END);
	hotspot_ysf_air_tx_done(true);
	hotspot_ysf_poll(1);
	next_call_keys();
}

static void test_refused_lost_terminator(void)
{
	// the header arrives after the refusal
	start();
	feed(YSF_FI_HEADER, 0, 0);
	feed(YSF_FI_COMMS, 1, 0);
	feed(YSF_FI_COMMS, 2, 0);
	hotspot_ysf_poll(0);
	hotspot_ysf_air_tx_done(false);
	hotspot_ysf_poll(1);
	CHECK(feed(YSF_FI_COMMS, 3, 2) == 0);
	CHECK(!hotspot_ysf_transmitting());
	next_call_keys();

	// and queued behind the refused call before the refusal comes
	start();
	feed(YSF_FI_HEADER, 0, 0);
	feed(YSF_FI_COMMS, 1, 0);
	feed(YSF_FI_COMMS, 2, 0);
	hotspot_ysf_poll(0);
	feed(YSF_FI_HEADER, 3000, 0);
	feed(YSF_FI_COMMS, 3001, 0);
	feed(YSF_FI_COMMS, 3002, 0);
	hotspot_ysf_air_tx_done(false);
	hotspot_ysf_poll(1);
	CHECK(hotspot_ysf_space() == 11);
	CHECK(keys == 2);
	CHECK(next_is_idle());
	CHECK(next_is(YSF_FI_HEADER, 3000));
}

// A follow-on call dropped as stale takes its flag with it: a single frame after it doesn't key alone
static void test_stale_after_follow(void)
{
	start();
	feed(YSF_FI_HEADER, 0, 0);
	feed(YSF_FI_TERM, 1, 0);
	hotspot_ysf_poll(0);
	feed(YSF_FI_HEADER, 2, 0);
	for (unsigned i = 0; i < 4; i++)
		next();
	ready = false;
	hotspot_ysf_air_tx_done(true);
	hotspot_ysf_poll(1000);
	CHECK(stats().stale_drops == 1);
	ready = true;
	feed(YSF_FI_COMMS, 3, 1001);
	hotspot_ysf_poll(1001);
	CHECK(keys == 1);
}

// A dropped call without its terminator, then a call without a header: 1 s of silence ends the drop
static void test_drop_ends_after_silence(void)
{
	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	hotspot_ysf_air_tx_done(false);
	hotspot_ysf_poll(1);
	// each dropped frame restarts the second
	CHECK(feed(YSF_FI_COMMS, 3, 999) == 0);
	CHECK(feed(YSF_FI_COMMS, 4, 1998) == 0);
	CHECK(!hotspot_ysf_transmitting());
	CHECK(feed(YSF_FI_COMMS, 3000, 2998) == 0);
	CHECK(hotspot_ysf_transmitting());
	feed(YSF_FI_COMMS, 3001, 2998);
	feed(YSF_FI_COMMS, 3002, 2998);
	hotspot_ysf_poll(2998);
	CHECK(keys == 2);
	CHECK(next_is_idle());
	CHECK(next_is(YSF_FI_COMMS, 3000));
}

// A frame whose FICH doesn't decode, whatever it was meant to be
static uint8_t feed_bad_fich(uint8_t fi, unsigned n, uint32_t now_ms)
{
	uint8_t frame[YSF_FRAME_BYTES];
	ysf_fich_t f;

	make(frame, fi, n);
	memset(frame + 5, 0, 25);		// the FICH's 100 symbols
	CHECK(!ysf_frame_decode_fich(frame, &f));
	return hotspot_ysf_net_frame(frame, now_ms);
}

static void test_bad_fich_is_comms(void)
{
	start();
	feed(YSF_FI_HEADER, 0, 0);
	CHECK(feed_bad_fich(YSF_FI_TERM, 1, 0) == 0);
	hotspot_ysf_poll(0);
	CHECK(keys == 0);		// not the terminator that keys at once

	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	hotspot_ysf_poll(0);
	hotspot_ysf_air_tx_done(false);
	hotspot_ysf_poll(1);
	CHECK(feed_bad_fich(YSF_FI_TERM, 3, 2) == 0);
	CHECK(feed(YSF_FI_COMMS, 4, 3) == 0);
	CHECK(!hotspot_ysf_transmitting());	// the drop goes on
}

// ---- Uplink ----

static void heard(uint8_t fi, unsigned n, int16_t rssi_dbm)
{
	uint8_t frame[YSF_FRAME_BYTES];

	make(frame, fi, n);
	hotspot_ysf_air_rx(frame, rssi_dbm);
}

// The i'th thing sent up is the frame make(fi, n) gives, with these RSSI bytes
static bool sent_frame(unsigned i, uint8_t fi, unsigned n, uint8_t hi, uint8_t lo)
{
	uint8_t want[YSF_FRAME_BYTES];

	make(want, fi, n);
	return i < nups && ups[i].command == MMDVM_YSF_DATA && ups[i].len == 123 && ups[i].payload[0] == 0x01 &&
	       !memcmp(ups[i].payload + 1, want, sizeof(want)) && ups[i].payload[121] == hi &&
	       ups[i].payload[122] == lo;
}

static bool sent_lost(unsigned i)
{
	return i < nups && ups[i].command == MMDVM_YSF_LOST && ups[i].len == 0;
}

static void test_uplink_frames(void)
{
	start();
	heard(YSF_FI_HEADER, 0, -80);
	heard(YSF_FI_COMMS, 1, -80);
	heard(YSF_FI_TERM, 2, -80);
	CHECK(nups == 0);		// sent from the host link task's poll
	hotspot_ysf_poll(0);
	CHECK(nups == 3);
	CHECK(sent_frame(0, YSF_FI_HEADER, 0, 0, -80 + 151));
	CHECK(sent_frame(1, YSF_FI_COMMS, 1, 0, -80 + 151));
	CHECK(sent_frame(2, YSF_FI_TERM, 2, 0, -80 + 151));
	CHECK(stats().rf_frames_up == 3);
}

static void test_rssi_unknown(void)
{
	start();
	heard(YSF_FI_COMMS, 0, 0);
	hotspot_ysf_poll(0);
	CHECK(nups == 1);
	CHECK(sent_frame(0, YSF_FI_COMMS, 0, 0, 0));
}

static void test_lost_after_call(void)
{
	start();
	hotspot_ysf_air_lost();
	hotspot_ysf_poll(0);
	CHECK(nups == 0);
	CHECK(stats().rf_lost == 0);

	heard(YSF_FI_HEADER, 0, -80);
	heard(YSF_FI_TERM, 1, -80);
	hotspot_ysf_air_lost();
	hotspot_ysf_poll(1);
	CHECK(nups == 3);
	CHECK(sent_lost(2));
	CHECK(stats().rf_lost == 1);
	hotspot_ysf_air_lost();
	hotspot_ysf_poll(2);
	CHECK(nups == 3);
}

static void test_receiving_blocks_tx(void)
{
	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	CHECK(!hotspot_ysf_receiving());
	heard(YSF_FI_COMMS, 100, -80);
	hotspot_ysf_poll(0);
	CHECK(hotspot_ysf_receiving());
	CHECK(hotspot_ysf_space() == 0);
	CHECK(feed(YSF_FI_COMMS, 3, 0) == 0);
	CHECK(stats().rx_drops == 1);
	hotspot_ysf_poll(1);
	CHECK(keys == 0);
	hotspot_ysf_air_lost();
	hotspot_ysf_poll(2);
	CHECK(!hotspot_ysf_receiving());
	CHECK(keys == 1);
	CHECK(hotspot_ysf_space() == 11);

	// a call longer than the queued frames last: they go stale, and all the space is back
	start();
	for (unsigned i = 0; i < 3; i++)
		feed(YSF_FI_COMMS, i, 0);
	heard(YSF_FI_COMMS, 100, -80);
	hotspot_ysf_poll(1000);
	CHECK(stats().stale_drops == 3);
	hotspot_ysf_air_lost();
	hotspot_ysf_poll(1100);
	CHECK(hotspot_ysf_space() == 14);
	for (unsigned i = 3; i < 6; i++)
		feed(YSF_FI_COMMS, i, 1100);
	hotspot_ysf_poll(1100);
	CHECK(keys == 1);
}

static void test_lost_never_dropped(void)
{
	start();
	for (unsigned i = 0; i < 12; i++)
		heard(YSF_FI_COMMS, i, -80);
	hotspot_ysf_air_lost();
	hotspot_ysf_poll(0);
	CHECK(nups == 9);
	for (unsigned i = 0; i < 8; i++)
		CHECK(sent_frame(i, YSF_FI_COMMS, i, 0, -80 + 151));
	CHECK(sent_lost(8));
	CHECK(stats().up_overflow == 4);
	CHECK(hotspot_ysf_rx_overflow());
	CHECK(!hotspot_ysf_rx_overflow());
	hotspot_ysf_poll(1);
	CHECK(nups == 9);
	heard(YSF_FI_COMMS, 20, -80);	// and the ring takes frames again
	hotspot_ysf_poll(2);
	CHECK(sent_frame(9, YSF_FI_COMMS, 20, 0, -80 + 151));
}

static void test_uplink_off(void)
{
	start();
	hotspot_ysf_set_uplink(false);
	heard(YSF_FI_HEADER, 0, -80);
	hotspot_ysf_poll(0);
	CHECK(hotspot_ysf_receiving());	// the radio can't transmit over a call, heard up or not
	hotspot_ysf_air_lost();
	hotspot_ysf_poll(1);
	CHECK(!hotspot_ysf_receiving());
	CHECK(nups == 0);
	CHECK(stats().rf_frames_up == 0);
	CHECK(stats().rf_lost == 0);
	hotspot_ysf_set_uplink(true);
	heard(YSF_FI_HEADER, 1, -80);
	hotspot_ysf_air_lost();
	hotspot_ysf_poll(2);
	CHECK(nups == 2);
	CHECK(sent_frame(0, YSF_FI_HEADER, 1, 0, -80 + 151));
	CHECK(sent_lost(1));
}

static void test_retune_sends_lost(void)
{
	start();
	heard(YSF_FI_HEADER, 0, -80);
	hotspot_ysf_poll(0);
	heard(YSF_FI_COMMS, 1, -80);	// still in the ring at the retune
	hotspot_ysf_retune();
	CHECK(nups == 2);
	CHECK(sent_lost(1));
	CHECK(!hotspot_ysf_receiving());
	CHECK(stats().rf_lost == 1);
	hotspot_ysf_poll(1);
	CHECK(nups == 2);
	hotspot_ysf_retune();		// no call open: nothing to close
	CHECK(nups == 2);
}

// The session's end with a call being heard: its YSF_LOST only when the host stays (back to DMR)
static void test_end_sends_lost(void)
{
	start();
	heard(YSF_FI_HEADER, 0, -80);
	hotspot_ysf_poll(0);
	hotspot_ysf_end(false);
	CHECK(nups == 1);
	CHECK(!hotspot_ysf_receiving());
	start();
	heard(YSF_FI_HEADER, 0, -80);
	hotspot_ysf_poll(0);
	heard(YSF_FI_COMMS, 1, -80);	// still in the ring: dropped
	hotspot_ysf_end(true);
	CHECK(nups == 2);
	CHECK(sent_lost(1));
	CHECK(!hotspot_ysf_receiving());
	CHECK(stats().rf_lost == 1);
	hotspot_ysf_poll(1);
	CHECK(nups == 2);
}

// A call heard that ends without the receiver's loss (the session closed for a CW ID or opened again after a refused
// key, the framer reset at a retune) is closed HS_YSF_STALE_MS after its last frame, as the loss would close it: the
// space and the keying come back
static void test_rx_timeout(void)
{
	start();
	heard(YSF_FI_HEADER, 0, -80);
	hotspot_ysf_poll(0);
	heard(YSF_FI_COMMS, 1, -80);
	hotspot_ysf_poll(100);
	hotspot_ysf_poll(100 + HS_YSF_STALE_MS - 1);
	CHECK(hotspot_ysf_receiving());
	CHECK(hotspot_ysf_space() == 0);
	CHECK(nups == 2);
	hotspot_ysf_poll(100 + HS_YSF_STALE_MS);
	CHECK(!hotspot_ysf_receiving());
	CHECK(nups == 3);
	CHECK(sent_lost(2));
	CHECK(stats().rf_lost == 1);
	CHECK(hotspot_ysf_space() == 14);
	for (unsigned i = 0; i < 3; i++)
		CHECK(feed(YSF_FI_COMMS, i, 1200) == 0);
	hotspot_ysf_poll(1200);
	CHECK(keys == 1);
	CHECK(stats().rx_drops == 0);
	hotspot_ysf_air_lost();		// the receiver's loss after all: nothing more goes up
	hotspot_ysf_poll(1201);
	CHECK(nups == 3);
	CHECK(stats().rf_lost == 1);

	// Frames that waited in the ring while the host link task was held up count from the poll that sends them
	start();
	heard(YSF_FI_HEADER, 0, -80);
	hotspot_ysf_poll(0);
	heard(YSF_FI_COMMS, 1, -80);
	hotspot_ysf_poll(5000);
	CHECK(hotspot_ysf_receiving());
	CHECK(nups == 2);

	// Nothing going up (POCSAG state): receiving ends the same way, without a YSF_LOST
	start();
	hotspot_ysf_set_uplink(false);
	heard(YSF_FI_HEADER, 0, -80);
	hotspot_ysf_poll(0);
	hotspot_ysf_poll(HS_YSF_STALE_MS);
	CHECK(!hotspot_ysf_receiving());
	CHECK(nups == 0);
}

// A header naming its source
static void head(uint8_t frame[YSF_FRAME_BYTES], const char *src)
{
	uint8_t csd1[YSF_CSD_BYTES], csd2[YSF_CSD_BYTES];

	memset(csd1, ' ', sizeof(csd1));
	memset(csd2, ' ', sizeof(csd2));
	memcpy(csd1, "ALL", 3);
	memcpy(csd1 + YSF_CS_LEN, src, strlen(src));
	make(frame, YSF_FI_HEADER, 0);
	ysf_csd_put(frame, csd1, csd2);
}

static void test_last_call(void)
{
	uint8_t frame[YSF_FRAME_BYTES];
	char cs[YSF_CS_LEN + 1];
	bool from_net = true;

	start();
	hotspot_ysf_last_call(cs, &from_net);
	CHECK(!strcmp(cs, ""));
	head(frame, "Q0TEST");
	hotspot_ysf_air_rx(frame, -80);
	hotspot_ysf_poll(0);
	hotspot_ysf_last_call(cs, &from_net);
	CHECK(!strcmp(cs, "Q0TEST"));
	CHECK(!from_net);
	hotspot_ysf_air_lost();
	hotspot_ysf_poll(1);
	head(frame, "N0CALL");
	CHECK(hotspot_ysf_net_frame(frame, 2) == 0);
	hotspot_ysf_last_call(cs, &from_net);
	CHECK(!strcmp(cs, "N0CALL"));
	CHECK(from_net);
}

static void test_transmitting_flag(void)
{
	start();
	CHECK(!hotspot_ysf_transmitting());
	feed(YSF_FI_HEADER, 0, 0);
	CHECK(hotspot_ysf_transmitting());
	feed(YSF_FI_TERM, 1, 0);
	hotspot_ysf_poll(0);
	for (unsigned i = 0; i < 4; i++) {
		next();
		CHECK(hotspot_ysf_transmitting());
	}
	hotspot_ysf_air_tx_done(true);
	hotspot_ysf_poll(1);
	CHECK(!hotspot_ysf_transmitting());
}

int main(void)
{
	test_space_idle();
	test_key_at_three();
	test_not_ready();
	test_key_on_terminator();
	test_tx_sequence();
	test_inflight_margin();
	test_gap_fill();
	test_back_to_back();
	test_stall_late_entry();
	test_timeout();
	test_stale();
	test_abort_before_prime();
	test_abort_keeps_new_frames();
	test_session_end();
	test_refused();
	test_refused_mid_call();
	test_timeout_lost_terminator();
	test_refused_lost_terminator();
	test_stale_after_follow();
	test_drop_ends_after_silence();
	test_bad_fich_is_comms();
	test_uplink_frames();
	test_rssi_unknown();
	test_lost_after_call();
	test_receiving_blocks_tx();
	test_lost_never_dropped();
	test_uplink_off();
	test_retune_sends_lost();
	test_end_sends_lost();
	test_rx_timeout();
	test_last_call();
	test_transmitting_flag();
	printf("%s: %d failures\n", failures ? "FAILED" : "PASSED", failures);
	return failures != 0;
}
