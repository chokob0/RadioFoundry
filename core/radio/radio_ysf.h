// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// YSF conventional voice on the VFO or a YSF channel, the radio core's side: the engine (core/ysf/ysf_engine.h,
// lyra's) in the memory it runs in, its voice frames to and from the vocoder the board hosts for DMR
// (core/dmr/ambe), and a compact view for the radio view. radio_sm.c decides when YSF runs and keys the transmitter
// (radio_air.h), as for D-STAR and NXDN.
//
// Voice is half-rate AMBE+2: V/D mode 1 and DN (V/D mode 2, what Yaesu radios send by default). VW (Voice FR, the
// full-rate vocoder) goes through P25's voice path (core/p25/p25Voice.h) where the build has it (RADIO_YSF_VW), else
// a VW call is shown but not played, as Data FR calls are. The source callsign is the digital modes' one (radio_callsign.h), or
// the codeplug's YSF identity record when it holds one; the VFO sends DN to ALL, DG-ID 0, wide deviation; a YSF
// channel's tag gives its own (docs/spec/ysf-codeplug.md).
#ifndef RADIO_YSF_H
#define RADIO_YSF_H

#include <stdbool.h>
#include <stdint.h>
#include "config.h"
#include "codeplug/codeplug.h"
#include "ysf/ysf_wiresx.h"	// ysf_wx_room_t, for the UI services whatever is built

#define RADIO_YSF_ON		0x01u
#define RADIO_YSF_RX		0x02u	// a call is being received
#define RADIO_YSF_PLAYED	0x04u	// ... and its voice plays
#define RADIO_YSF_NARROW	0x08u	// the deviation in force is narrow
#define RADIO_YSF_NO_SRC	0x10u	// no callsign: PTT refused

// WIRES-X (lyra's ysf_wiresx.h): what the last command to the node came to
enum {
	RADIO_WX_IDLE, RADIO_WX_WAITING, RADIO_WX_LINKED, RADIO_WX_UNLINKED,
	RADIO_WX_BUSY, RADIO_WX_OFFLINE, RADIO_WX_TIMEOUT, RADIO_WX_REFUSED,
	RADIO_WX_LISTED,	// a page of the node's rooms came (radio_get_ysf_wx_room)
};

// The node's last reply, for the WIRES-X screen (radio_get_ysf_wx)
typedef struct {
	uint32_t node_id, room;
	char node[11];
	char name[17];
	uint8_t state;		// RADIO_WX_*
	uint8_t command;	// the last command sent (YSF_WX_*)
	// The last page of rooms (RADIO_WX_LISTED, kept until the next list is asked for)
	uint16_t list_total;	// rooms the node has
	uint16_t list_start;	// the page's first room number (1-based)
	uint8_t list_count;	// rows (radio_get_ysf_wx_room 0..list_count-1)
	bool list_partial;	// part of the reply was lost
} radio_ysf_wx_view_t;

typedef struct {
	uint8_t flags;		// RADIO_YSF_*
	uint8_t tx;		// air_tx_state_t
	uint8_t dgid;		// the DG-ID of the call heard (0 none)
	uint8_t tx_dgid;	// the DG-ID PTT sends
	uint8_t wx_state;	// RADIO_WX_*: the node and room are read apart (radio_get_ysf_wx)
	uint16_t fit;		// AIR_FIT_* of the provider at the deviation in force, 0: nothing
	char src[11];		// the call heard now, or the last one
	char talk[11];		// where PTT goes (the destination)
} radio_ysf_view_t;

// VW calls play and a VW channel sends VW: the full-rate vocoder is P25's
#define RADIO_YSF_VW	(CONFIG_YSF && CONFIG_P25 && CONFIG_IMBE)

#if CONFIG_YSF
#include "radio/radio_air.h"
#include "ysf/ysf_engine.h"
#if RADIO_YSF_VW
#include "p25/p25Voice.h"
#endif

// What YSF runs in (P25's idle memory where it is lent, radio_p25.c): the engine and the WIRES-X exchange
typedef struct {
	ysf_engine_t eng;
#if RADIO_YSF_VW
	p25_voice_mem_t vw;	// the full-rate voice path's queues and state
#endif
	struct {
		radio_ysf_wx_view_t view;
		ysf_wx_rx_t rx;
		ysf_wx_reply_t reply;
		ysf_wx_list_t list;		// the last page of rooms, the radio task's
		uint32_t room, started_ms;
		uint8_t unit[YSF_WX_UNIT], sequence, command;
		volatile uint8_t expected;	// the reply awaited (YSF_WX_*), 0: none
		// The provider fills reply while ready is false; the radio task copies it to view, then clears ready
		volatile bool ready;
		bool staged, transmitting;
	} wx;
} radio_ysf_mem_t;

extern const radio_air_ops_t radio_ysf_air;
void radio_ysf_init(void);
// The board's provider gives YSF something (receive or transmit) at either deviation
bool radio_ysf_fits(void);
// A YSF channel from the codeplug (its kind): the radio core's mode, 12.5 kHz. False: not one, or not on this board
bool radio_ysf_take(channel_t *ch);
// Radio task. number: the stored channel ch is (0: the VFO). False: no memory, no provider or no fit
bool radio_ysf_begin(const channel_t *ch, uint16_t number);
void radio_ysf_end(void);
bool radio_ysf_running(void);
// Running without a callsign (the last PTT's check): PTT is refused for it
bool radio_ysf_no_call(void);
void radio_ysf_retuned(void);
bool radio_ysf_poll(radio_ysf_view_t *v);

// WIRES-X, radio task. stage: command (YSF_WX_*) to the node, room for a link (the 1-based start for a list); air_key then sends it as one Data FR
// burst, a transmission of the radio's own. False: not running, no transmit, no callsign, or a reply still awaited
bool radio_ysf_wx_stage(uint8_t command, uint32_t room, uint32_t now_ms);
bool radio_ysf_wx_transmitting(void);
void radio_ysf_wx_refused(void);
// The node's reply taken, or none in 6 s after the burst (a list: 12 s)
void radio_ysf_wx_tick(uint32_t now_ms);
// The node's last reply (any task, under the radio view's lock: radio_get_ysf_wx)
void radio_ysf_wx_snapshot(radio_ysf_wx_view_t *out);
// How many times the WIRES-X screens read it: a count that moves means one is open (dual watch holds there)
uint32_t radio_ysf_wx_reads(void);
// Row i of the last page of rooms (same lock). False: no such row
bool radio_ysf_wx_room(uint8_t i, ysf_wx_room_t *out);
#endif

#endif
