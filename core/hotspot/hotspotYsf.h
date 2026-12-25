// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// From zyphost's BARF; the queues in borrowed memory are M17Forge's
// The YSF hotspot's engine (docs/spec/mmdvm-protocol.md 2.15): between the MMDVM host's 120-byte YSF frames and
// the air. The frames go on air as they are, one transmission per call.
//
// The downlink queue is a ring with one producer, the host link task, and one consumer, whoever calls
// hotspot_ysf_air_tx_next() (the radio task while it primes, then the air interface's transmit side). The uplink ring
// is its mirror: the air provider's task hands in what it hears, the host link task sends it up. No RTOS and no board
// globals here, so it runs in the host tests; everything except the air calls is the host link task's.
#ifndef RFOUNDRY_HOTSPOT_YSF_H
#define RFOUNDRY_HOTSPOT_YSF_H

#include <stdbool.h>
#include <stdint.h>

#include "hotspot/hotspot.h"
#include "ysf/ysf_frame.h"

#define HS_YSF_QUEUE		16	// frames kept for the air, 100 ms each
#define HS_YSF_MARGIN		2	// kept out of the space reported, for frames already on their way
#define HS_YSF_KEY_FRAMES	3	// queued before keying, unless the terminator is: more than the host's jitter
#define HS_YSF_GAP_FRAMES	10	// idle frames in a row that end a transmission: 1 s
#define HS_YSF_TX_MAX_FRAMES	1800	// the transmit time limit: 3 minutes
#define HS_YSF_STALE_MS		1000	// frames never keyed are dropped, a call heard closed, this long after its last
#define HS_YSF_UP_FRAMES	8	// frames kept for the host on the way up
#define HS_YSF_IDLE_BYTE	0x77	// fills the preamble and a gap: idle symbols

typedef enum { HS_YSF_TX_FRAME, HS_YSF_TX_IDLE, HS_YSF_TX_END } hs_ysf_tx_t;

typedef struct {
	uint32_t net_frames, net_calls, net_full, rx_drops, stale_drops, tx_keys, tx_refused, tx_gaps, tx_timeouts;
	uint32_t rf_frames_up, rf_lost, up_overflow;
} hotspot_ysf_stats_t;

// The queues, about 3.5 KB: in the memory the channel air modes share, idle in hotspot mode, not in RAM of their own.
// The radio task gives it before the session opens and takes it back before anything else uses it
typedef struct {
	struct {
		uint8_t frame[YSF_FRAME_BYTES];
		uint8_t fi;		// its FICH's, YSF_FI_COMMUNICATION if that didn't decode
	} queue[HS_YSF_QUEUE];
	struct {
		uint8_t frame[YSF_FRAME_BYTES];
		int16_t rssi_dbm;
		bool lost;		// no frame: the receiver lost the call here
	} up[HS_YSF_UP_FRAMES];
	ysf_dch_work_t work;		// host link task
} hotspot_ysf_mem_t;
void hotspot_ysf_give(hotspot_ysf_mem_t *mem);
// The air session is closed. False: the host link task is in the middle of a copy; ask again after letting it run (it
// never waits for the radio task there). True: it touches the memory no more
bool hotspot_ysf_take(void);

void hotspot_ysf_init(const hotspot_radio_ops_t *radio, hotspot_send_fn send);
void hotspot_ysf_begin(void);		// session start: everything empty
// Session end: transmission aborted, everything dropped. lost: the host stays (back to DMR), so a call being heard gets
// its YSF_LOST first
void hotspot_ysf_end(bool lost);

// A YSF_DATA frame from the host. 0 if taken (or dropped as the rest of a call that can't go out), else
// MMDVM_NAK_FULL
uint8_t hotspot_ysf_net_frame(const uint8_t frame[YSF_FRAME_BYTES], uint32_t now_ms);
// GET_STATUS: 0 until ysf_ready, 0 while receiving, else free - 2. Host link task only: asking ysf_ready may post a
// lost session request
uint8_t hotspot_ysf_space(void);
uint8_t hotspot_ysf_space_shown(void);	// the space GET_STATUS last gave; only reads, so any task may call it
bool hotspot_ysf_transmitting(void);	// from the first frame queued until the transmission's tx_done
void hotspot_ysf_idle(void);		// SET_MODE 00: transmission ends at once, queue dropped
void hotspot_ysf_retune(void);		// SET_FREQ: as idle, and a call being heard gets its YSF_LOST first
void hotspot_ysf_poll(uint32_t now_ms);	// sends up what was heard, keying and the queue's timers; run every few ms
bool hotspot_ysf_tx_overflow(void);	// sticky until read: a host frame was refused for lack of space
void hotspot_ysf_get_stats(hotspot_ysf_stats_t *s);
// From the first frame drained until its YSF_LOST is drained, or until HS_YSF_STALE_MS without a frame
bool hotspot_ysf_receiving(void);
bool hotspot_ysf_rx_overflow(void);	// sticky until read: a frame heard was dropped for lack of space
// false (POCSAG state): what is heard is drained and dropped, nothing goes up, no YSF_LOST
void hotspot_ysf_set_uplink(bool on);
// The last call either way, for the hotspot screen: source callsign from its header's CSD1 (trailing spaces cut,
// "" until a header was seen), from_net true for a host call
void hotspot_ysf_last_call(char out[YSF_CALLSIGN_LEN + 1], bool *from_net);

// Provider's task (the radio task while it primes): the next frame to send into frame. HS_YSF_TX_IDLE fills it
// with idle symbols; HS_YSF_TX_END leaves it alone and ends the transmission
hs_ysf_tx_t hotspot_ysf_air_tx_next(uint8_t frame[YSF_FRAME_BYTES]);
// Radio task: the transmission asked for by ysf_key is over (sent: it went on air; false: refused or failed)
void hotspot_ysf_air_tx_done(bool sent);
// Provider's task: a frame the framer cut (as received), and the framer's rx_lost
void hotspot_ysf_air_rx(const uint8_t hard[YSF_FRAME_BYTES], int16_t rssi_dbm);
void hotspot_ysf_air_lost(void);

#endif
