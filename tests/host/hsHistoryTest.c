// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The hotspot's list of recent callers (core/ui/hs_history.c): who it adds from the hotspot's view, the order, the
// times and the capacity. Built with the YSF hotspot and without it.
#include <stdio.h>
#include <string.h>
#include "ui/hs_history.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static hotspot_view_t dmr(uint32_t src, bool net, bool live)
{
	hotspot_view_t v = { .running = true, .src = src, .from_net = net };

	v.transmitting = net && live;
	v.receiving = !net && live;
	v.rf_call = v.receiving;
	return v;
}

#if CONFIG_HOTSPOT_YSF
static hotspot_view_t ysf(const char *call, bool net, bool live)
{
	hotspot_view_t v = dmr(0, net, live);

	v.ysf = true;
	snprintf(v.ysf_call, sizeof(v.ysf_call), "%s", call);
	return v;
}
#endif

static void note(hs_history_t *h, hotspot_view_t v, uint32_t now_ms)
{
	hs_history_note(h, &v, now_ms);
}

static void empty_view_adds_nothing(void)
{
	hs_history_t h = { 0 };

	note(&h, dmr(0, false, false), 1000);
	note(&h, dmr(0, false, true), 2000);
	CHECK(hs_history_count(&h) == 0);
	CHECK(hs_history_get(&h, 0) == NULL);
}

// A caller, live then not, keeps the time it was last heard on the air
static void age_from_end(void)
{
	hs_history_t h = { 0 };

	note(&h, dmr(3100001, false, true), 1000);
	note(&h, dmr(3100001, false, true), 5000);
	note(&h, dmr(3100001, false, false), 9000);
	CHECK(hs_history_count(&h) == 1);
	CHECK(hs_history_get(&h, 0)->id == 3100001);
	CHECK(!hs_history_get(&h, 0)->live);
	CHECK(hs_history_get(&h, 0)->ms == 5000);
	CHECK(hs_history_get(&h, 1) == NULL);
}

static void repeat_moves_to_top_dmr(void)
{
	hs_history_t h = { 0 };

	note(&h, dmr(3100001, false, true), 1000);
	note(&h, dmr(3100002, false, true), 2000);
	CHECK(!hs_history_get(&h, 1)->live);	// the one who is no longer the caller
	note(&h, dmr(3100001, true, true), 3000);
	CHECK(hs_history_count(&h) == 2);
	CHECK(hs_history_get(&h, 0)->id == 3100001);
	CHECK(hs_history_get(&h, 0)->net && hs_history_get(&h, 0)->live);
	CHECK(hs_history_get(&h, 0)->ms == 3000);
	CHECK(hs_history_get(&h, 1)->id == 3100002);
	CHECK(!hs_history_get(&h, 1)->live);
}

static void capacity(void)
{
	hs_history_t h = { 0 };

	for (uint32_t i = 0; i < HS_HISTORY_MAX + 2; i++) {
		note(&h, dmr(3100000 + i, false, true), 1000 * i);
	}
	CHECK(hs_history_count(&h) == HS_HISTORY_MAX);
	for (uint8_t i = 0; i < HS_HISTORY_MAX; i++) {
		CHECK(hs_history_get(&h, i)->id == 3100000u + HS_HISTORY_MAX + 1 - i);	// the two oldest dropped
	}
	CHECK(hs_history_get(&h, HS_HISTORY_MAX) == NULL);
}

// hal_millis() wraps: the order is the order of the notes, never a comparison of times
static void wrap(void)
{
	hs_history_t h = { 0 };

	note(&h, dmr(3100001, false, true), UINT32_MAX - 10);
	note(&h, dmr(3100002, false, true), 20);
	CHECK(hs_history_get(&h, 0)->id == 3100002);
	CHECK(hs_history_get(&h, 0)->live && hs_history_get(&h, 0)->ms == 20);
	CHECK(hs_history_get(&h, 1)->id == 3100001);
	CHECK(hs_history_get(&h, 1)->ms == UINT32_MAX - 10);
}

// A view that names nobody (the hotspot started again) leaves the list, with nobody on the air
static void no_caller_ends_live(void)
{
	hs_history_t h = { 0 };

	note(&h, dmr(3100001, false, true), 1000);
	note(&h, dmr(0, false, false), 2000);
	CHECK(hs_history_count(&h) == 1);
	CHECK(!hs_history_get(&h, 0)->live);
	CHECK(hs_history_get(&h, 0)->ms == 1000);
}

// The view keeps a call's ID long after the call: an idle view naming an earlier caller leaves the order and the times
static void stale_caller_stays(void)
{
	hs_history_t h = { 0 };

	note(&h, dmr(3100001, false, true), 1000);
	note(&h, dmr(3100001, false, false), 2000);
	note(&h, dmr(3100002, false, true), 3000);
	note(&h, dmr(3100002, false, false), 4000);
	note(&h, dmr(3100001, true, false), 9000);
	CHECK(hs_history_count(&h) == 2);
	CHECK(hs_history_get(&h, 0)->id == 3100002);
	CHECK(hs_history_get(&h, 1)->id == 3100001);
	CHECK(hs_history_get(&h, 1)->ms == 1000);
	CHECK(!hs_history_get(&h, 1)->net && !hs_history_get(&h, 1)->live);
}

// live follows the call's direction: a network call is on the air while sending, an RF one while receiving
static void live_follows_direction(void)
{
	hs_history_t h = { 0 };
	hotspot_view_t v = dmr(3100001, false, false);

	v.transmitting = true;
	note(&h, v, 1000);
	CHECK(!hs_history_get(&h, 0)->live);
	v = dmr(3100001, true, false);
	v.receiving = true;
	note(&h, v, 2000);
	CHECK(!hs_history_get(&h, 0)->live);
	CHECK(hs_history_get(&h, 0)->ms == 1000);
}

// The host's CW ID keys the transmitter after a network call: the caller is not on the air again
static void cw_id_is_no_call(void)
{
	hs_history_t h = { 0 };
	hotspot_view_t v = dmr(3100001, true, false);

	note(&h, dmr(3100001, true, true), 1000);
	note(&h, v, 2000);
	v.transmitting = true;
	v.cw = true;
	note(&h, v, 600000);
	CHECK(hs_history_count(&h) == 1);
	CHECK(!hs_history_get(&h, 0)->live);
	CHECK(hs_history_get(&h, 0)->ms == 1000);
}

// Bare carrier (noise, another station) after an RF call: receiving, but the caller is not on the air again
static void carrier_is_no_call(void)
{
	hs_history_t h = { 0 };
	hotspot_view_t v = dmr(3100001, false, false);

	note(&h, dmr(3100001, false, true), 1000);
	note(&h, v, 2000);
	v.receiving = true;
	note(&h, v, 600000);
	CHECK(!hs_history_get(&h, 0)->live);
	CHECK(hs_history_get(&h, 0)->ms == 1000);
}

// A view that only still names the call keeps the source it was last heard from
static void stale_view_keeps_source(void)
{
	hs_history_t h = { 0 };

	note(&h, dmr(3100001, true, true), 1000);
	note(&h, dmr(3100001, false, false), 2000);
	CHECK(hs_history_get(&h, 0)->net);
	note(&h, dmr(3100001, false, true), 3000);
	CHECK(!hs_history_get(&h, 0)->net);
}

#if CONFIG_HOTSPOT_YSF
// A YSF call joined late has no callsign until a header is heard
static void ysf_late_entry(void)
{
	hs_history_t h = { 0 };

	note(&h, ysf("", false, true), 1000);
	CHECK(hs_history_count(&h) == 0);
	note(&h, ysf("Q0TEST", false, true), 1100);
	CHECK(hs_history_count(&h) == 1);
	CHECK(strcmp(hs_history_get(&h, 0)->call, "Q0TEST") == 0);
	CHECK(hs_history_get(&h, 0)->ysf && hs_history_get(&h, 0)->id == 0);
	CHECK(!hs_history_get(&h, 0)->net && hs_history_get(&h, 0)->live);
}

static void repeat_moves_to_top(void)
{
	hs_history_t h = { 0 };

	note(&h, ysf("Q0ALF", false, true), 1000);
	note(&h, ysf("Q0BRV", false, true), 2000);
	note(&h, ysf("Q0ALF", true, true), 3000);
	CHECK(hs_history_count(&h) == 2);
	CHECK(strcmp(hs_history_get(&h, 0)->call, "Q0ALF") == 0);
	CHECK(hs_history_get(&h, 0)->net);
	CHECK(strcmp(hs_history_get(&h, 1)->call, "Q0BRV") == 0);
}

// A session switch keeps both kinds, and the view's other mode's caller is not used
static void dmr_and_ysf_apart(void)
{
	hs_history_t h = { 0 };
	hotspot_view_t v;

	note(&h, dmr(3100001, false, true), 1000);
	v = ysf("Q0TEST", false, true);
	v.src = 3100001;			// the DMR session's last ID stays in the view
	note(&h, v, 2000);
	CHECK(hs_history_count(&h) == 2);
	CHECK(hs_history_get(&h, 0)->ysf && hs_history_get(&h, 0)->id == 0);
	CHECK(!hs_history_get(&h, 1)->ysf && hs_history_get(&h, 1)->id == 3100001);
	CHECK(hs_history_get(&h, 1)->call[0] == '\0');
	note(&h, dmr(3100001, false, true), 3000);
	CHECK(hs_history_count(&h) == 2);
	CHECK(hs_history_get(&h, 0)->id == 3100001);
	CHECK(strcmp(hs_history_get(&h, 1)->call, "Q0TEST") == 0);
}
// Back from a YSF session, the view still has the DMR session's last ID
static void stale_dmr_after_ysf(void)
{
	hs_history_t h = { 0 };

	note(&h, dmr(3100001, false, true), 1000);
	note(&h, dmr(3100001, false, false), 2000);
	note(&h, ysf("Q0TEST", false, true), 3000);
	note(&h, ysf("Q0TEST", false, false), 4000);
	note(&h, dmr(3100001, false, false), 9000);
	CHECK(hs_history_count(&h) == 2);
	CHECK(strcmp(hs_history_get(&h, 0)->call, "Q0TEST") == 0);
	CHECK(hs_history_get(&h, 1)->id == 3100001);
	CHECK(hs_history_get(&h, 1)->ms == 1000);
}
#endif

int main(void)
{
	empty_view_adds_nothing();
	age_from_end();
	repeat_moves_to_top_dmr();
	capacity();
	wrap();
	no_caller_ends_live();
	stale_caller_stays();
	live_follows_direction();
	cw_id_is_no_call();
	carrier_is_no_call();
	stale_view_keeps_source();
#if CONFIG_HOTSPOT_YSF
	ysf_late_entry();
	repeat_moves_to_top();
	dmr_and_ysf_apart();
	stale_dmr_after_ysf();
#endif
	printf("%s\n", failures ? "hsHistoryTest FAILED" : "hsHistoryTest OK");
	return failures ? 1 : 0;
}
