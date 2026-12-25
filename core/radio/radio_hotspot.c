// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The radio core's side of the hotspot (see radio_hotspot.h)
#include "config.h"
#if CONFIG_HOTSPOT	// the whole file
#include <stddef.h>
#include <string.h>
#include "radio/radio_hotspot.h"
#include "radio/morse.h"
#if CONFIG_SFR
#include "hotspot/hotspotSfr.h"
#endif
#if CONFIG_HOTSPOT_YSF
#include "radio/radio_hs_ysf.h"
#include "hotspot/hotspotYsf.h"
#endif

static radio_hs_post_fn post_fn;
static volatile bool hs_active;		// published: the radio is in hotspot mode
static volatile bool hs_carrier;	// published: hotspot carrier
static volatile int16_t hs_rssi;	// published: the last status poll's RSSI (dBm)
static volatile uint32_t hs_serial;
static uint32_t orphan_ms;		// hotspot mode without a running hotspot since, 0 = not
// CW ID handover: written by the cw_id op (host link task) only while cw_busy is false, read by the radio task
static char cw_text[MORSE_TEXT_MAX];
static volatile uint8_t cw_len;
static volatile bool cw_pending;	// from the op until the radio task has ended (or refused) the ID
static radio_hs_cw_stats_t cw_stats;
#if CONFIG_HOTSPOT_YSF
static bool hs_ysf_can;			// board.air fits YSF receive and transmit: fixed, so asked once at init
static volatile bool hs_ysf_ready;	// published: the YSF air session is open in hotspot mode
// ysf_settled: ysf_session requests posted (host link task) and handled (radio task, acted on or refused); one whose
// post was lost waits here (host link task), the newest replacing an older one, until it is posted
static uint32_t ysf_posted, ysf_handled;
static bool ysf_unposted, ysf_unposted_on;
#endif

void radio_hs_init(radio_hs_post_fn post)
{
	post_fn = post;
	hs_active = false;
	hs_carrier = false;
	hs_rssi = 0;
	orphan_ms = 0;
	cw_len = 0;
	cw_pending = false;
#if CONFIG_HOTSPOT_YSF
	hs_ysf_can = radio_hs_ysf_can();	// after the board's radio init (app.c), which sets up board.air
	hs_ysf_ready = false;
	ysf_posted = 0;
	ysf_unposted = false;
	__atomic_store_n(&ysf_handled, 0, __ATOMIC_RELEASE);
#endif
}

// false: the request was lost (the radio task's queue stayed full)
static bool post(uint8_t type, int32_t arg, uint32_t arg2, bool must)
{
	radio_req_t req = { .type = type, .arg = arg, .arg2 = arg2 };

	return (post_fn != NULL) && post_fn(&req, must);
}

void radio_hs_publish(const radio_sm_t *sm)
{
	hs_active = sm->hotspot;
#if CONFIG_DMR
	hs_carrier = sm->hs_carrier;
#endif
	hs_rssi = sm->view.rssi_dbm;
#if CONFIG_HOTSPOT_YSF
	hs_ysf_ready = sm->hotspot && sm->hs_ysf && radio_hs_ysf_is_open();
#endif
#if CONFIG_SFR
	// The SFR mode's idle beacon follows the settings (rpt_beacon, on the roaming beacon interval and duration)
	hotspot_sfr_set_beacon(sm->set.rpt_beacon ? sm->set.roam_beacon_s : 0, sm->set.roam_beacon_len_s);
#endif
}

void radio_hs_watch(radio_sm_t *sm, uint32_t now_ms)
{
	if (!sm->hotspot || hotspot_running()) {
		orphan_ms = 0;
		return;
	}
	if (orphan_ms == 0) {
		orphan_ms = (now_ms != 0) ? now_ms : 1;
	} else if ((now_ms - orphan_ms) >= RADIO_HS_ORPHAN_MS) {
		radio_req_t req = { .type = RREQ_HS_LEAVE };

		radio_sm_request(sm, &req, now_ms);
		orphan_ms = 0;
	}
}

uint32_t radio_hs_serial(void)
{
	return hs_serial;
}

// --- hotspot_radio_ops_t, called from the host link task. None of them waits ---

// The request runs in the radio task, which is above the host link task: it has normally been handled by the time
// the post returns. If not (the board's retune sleeps while its synthesizer locks), false now; the hotspot asks again
// as soon as hs_is_active says the radio got there (a repeat while in hotspot mode is a no-op)
static bool hs_enter(uint32_t rx_hz)
{
	if (hs_active) {
		return true;
	}
	post(RREQ_HS_ENTER, (int32_t)rx_hz, 0, false);
	return hs_active;
}

static bool hs_is_active(void)
{
	return hs_active;
}

static bool hs_set_freq(uint32_t rx_hz, uint32_t tx_hz)
{
	if (!radio_sm_hotspot_freq_ok(rx_hz, tx_hz)) {
		return false;
	}
	post(RREQ_HS_FREQ, (int32_t)rx_hz, tx_hz, false);
	return true;
}

static void hs_set_power(uint8_t rf_level)
{
	post(RREQ_HS_POWER, rf_level, 0, false);
}

static void hs_leave(void)
{
	post(RREQ_HS_LEAVE, 0, 0, true);	// must not be lost: the channel comes back with it
}

static bool hs_carrier_fn(void)
{
	return hs_carrier;
}

static int16_t hs_rssi_fn(void)
{
	return hs_active ? hs_rssi : 0;
}

static void hs_changed(void)
{
	hs_serial++;
}

// SEND_CWID: the radio task keys it (FM, the board's TX tone); refused at once without hotspot mode
static bool hs_cw_id(const char *callsign, uint8_t len)
{
	if (!hs_active || cw_pending || len == 0) {
		return false;
	}
	if (len > MORSE_TEXT_MAX) {
		len = MORSE_TEXT_MAX;
	}
	memcpy(cw_text, callsign, len);
	cw_len = len;
	cw_pending = true;
	cw_stats.requests++;
	post(RREQ_HS_CWID, 0, 0, true);
	return true;
}

static bool hs_cw_busy(void)
{
	return cw_pending;
}

uint8_t radio_hs_cw_take(char *out, uint8_t cap)
{
	uint8_t n = cw_len;
	if (!cw_pending || n == 0) {
		return 0;
	}
	if (n > cap) {
		n = cap;
	}
	memcpy(out, cw_text, n);
	cw_len = 0;
	return n;
}

void radio_hs_cw_started(uint8_t wpm)
{
	cw_stats.wpm = wpm;
	cw_stats.active = true;
}

void radio_hs_cw_ended(bool sent, uint32_t ms)
{
	if (sent) {
		cw_stats.sent++;
		cw_stats.last_ms = ms;
	} else {
		cw_stats.refused++;
	}
	cw_stats.active = false;
	cw_len = 0;
	cw_pending = false;
}

void radio_hs_cw_get_stats(radio_hs_cw_stats_t *out)
{
	*out = cw_stats;
	out->active = cw_pending;
}

#if CONFIG_HOTSPOT_YSF
// --- The YSF session (hotspot.h): the radio task opens the YSF air session in the DMR keying's place (radio_sm.c,
// radio_hs_ysf.c) and keys it for the engine ---

static bool hs_ysf_can_fn(void)
{
	return hs_ysf_can;
}

// A session request not posted yet, posted now (must: waiting for room). False: lost again, it waits on
static bool ysf_post_unposted(bool must)
{
	if (!ysf_unposted) {
		return true;
	}
	if (!post(RREQ_HS_YSF, ysf_unposted_on ? 1 : 0, 0, must)) {
		return false;
	}
	ysf_unposted = false;
	ysf_posted++;
	return true;
}

// The engine waits for ysf_settled before it starts the DMR modem or opens a session again, so a close still in the
// queue never lands after what follows it. A post that is lost waits, and is posted again by the next settled or
// ready check: a lost close would let the DMR modem start under the open air session
static void hs_ysf_session(bool on)
{
	ysf_unposted = true;	// replaces one still waiting
	ysf_unposted_on = on;
	(void)ysf_post_unposted(true);
}

// False until every session request is posted and the radio task has handled it
static bool hs_ysf_settled(void)
{
	return ysf_post_unposted(true) && __atomic_load_n(&ysf_handled, __ATOMIC_ACQUIRE) == ysf_posted;
}

// Radio task: an RREQ_HS_YSF handled (acted on or refused). Its release orders the session's open or close before it
void radio_hs_ysf_handled(void)
{
	__atomic_store_n(&ysf_handled, ysf_handled + 1, __ATOMIC_RELEASE);
}

// The engine asks while it has frames and for each GET_STATUS: a lost open is posted again here, while the session
// runs, without waiting for room (ops never hold up an MMDVM reply)
static bool hs_ysf_ready_fn(void)
{
	return ysf_post_unposted(false) && hs_ysf_ready;
}

// Every key is answered once (radio_sm.c answers the ones it gets); a lost one here, at once
static void hs_ysf_key(void)
{
	if (!post(RREQ_HS_YSF_KEY, 0, 0, true)) {
		radio_hs_ysf_done(false);
	}
}

// A lost abort leaves the engine's own: its abort flag ends the transmission at the next frame
static void hs_ysf_abort(void)
{
	(void)post(RREQ_HS_YSF_ABORT, 0, 0, true);
}
#endif

const hotspot_radio_ops_t radio_hs_ops = {
	.enter = hs_enter, .active = hs_is_active, .set_freq = hs_set_freq, .set_power = hs_set_power, .leave = hs_leave,
	.carrier = hs_carrier_fn, .changed = hs_changed, .rssi_dbm = hs_rssi_fn,
	.cw_id = hs_cw_id, .cw_busy = hs_cw_busy,	// keyed by the radio task (radio_sm.c cw_*), on boards with tx_tone
#if CONFIG_HOTSPOT_YSF
	.ysf_can = hs_ysf_can_fn, .ysf_session = hs_ysf_session, .ysf_settled = hs_ysf_settled,
	.ysf_ready = hs_ysf_ready_fn, .ysf_key = hs_ysf_key, .ysf_abort = hs_ysf_abort,
#endif
};

#endif	// CONFIG_HOTSPOT
