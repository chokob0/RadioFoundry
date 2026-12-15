// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// YSF conventional voice on the VFO or a YSF channel, the radio core's side: the engine (core/ysf/ysf_engine.h,
// lyra's) in the memory it runs in, its voice frames to and from the vocoder the board hosts for DMR
// (core/dmr/ambe), and a compact view for the radio view. radio_sm.c decides when YSF runs and keys the transmitter
// (radio_air.h), as for D-STAR and NXDN.
//
// Voice is half-rate AMBE+2: V/D mode 1 and DN (V/D mode 2, what Yaesu radios send by default). VW (Voice FR, IMBE)
// and Data FR calls are shown but not played. The source callsign is the digital modes' one (radio_callsign.h), or
// the codeplug's YSF identity record when it holds one; the VFO sends DN to ALL, DG-ID 0, wide deviation; a YSF
// channel's tag gives its own (docs/spec/ysf-codeplug.md).
#ifndef RADIO_YSF_H
#define RADIO_YSF_H

#include <stdbool.h>
#include <stdint.h>
#include "config.h"
#include "codeplug/codeplug.h"

#define RADIO_YSF_ON		0x01u
#define RADIO_YSF_RX		0x02u	// a call is being received
#define RADIO_YSF_PLAYED	0x04u	// ... and its voice plays
#define RADIO_YSF_NARROW	0x08u	// the deviation in force is narrow
#define RADIO_YSF_NO_SRC	0x10u	// no callsign: PTT refused

typedef struct {
	uint8_t flags;		// RADIO_YSF_*
	uint8_t tx;		// air_tx_state_t
	uint8_t dgid;		// the DG-ID of the call heard (0 none)
	uint8_t tx_dgid;	// the DG-ID PTT sends
	uint16_t fit;		// AIR_FIT_* of the provider at the deviation in force, 0: nothing
	char src[11];		// the call heard now, or the last one
	char talk[11];		// where PTT goes (the destination)
} radio_ysf_view_t;

#if CONFIG_YSF
#include "radio/radio_air.h"
#include "ysf/ysf_engine.h"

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
#endif

#endif
