// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
#ifndef YSF_WIRESX_H
#define YSF_WIRESX_H

#include "ysf_rx.h"

enum { YSF_WX_UNIT = 20, YSF_WX_ID_MAX = 99999 };

typedef enum {
	YSF_WX_DX = 1, YSF_WX_LINK, YSF_WX_UNLINK,
	YSF_WX_ALL,	// the node's rooms, a page of YSF_WX_PAGE from a 1-based start (ALL_REQ, YSFGateway's room list)
} ysf_wx_command_t;

typedef enum {
	YSF_WX_OFFLINE, YSF_WX_BUSY, YSF_WX_UNLINKED, YSF_WX_LINKED,
} ysf_wx_status_t;

typedef struct {
	uint32_t node_id, room;
	char node[YSF_CALLSIGN_LEN + 1];
	char name[17];
	uint8_t command, status;
} ysf_wx_reply_t;

// A reply in Data FR: up to four blocks (BN 0..BT) of FN 1..FT. FN1 carries one data unit in DCH-2 (the first byte of
// a block after the first is a 0x00 filler), FN2..7 two (DCH-1, DCH-2). A list (ALL) is 1031 bytes, four blocks; a DX
// or connect reply one block. Units are kept as they come, in any order, so a lost frame loses only its own bytes
enum {
	YSF_WX_BLOCKS = 4,
	YSF_WX_BLOCK_UNITS = 13,			// FN1 + FN2..7 x 2
	YSF_WX_DATA_MAX = 260 + 3 * 259,		// 1037
};

typedef struct {
	uint8_t data[YSF_WX_DATA_MAX + 3];
	uint64_t have;		// units received (bit = BN * 13 + unit)
	uint8_t bt;		// BT of the reply in hand, 0xff: none
	uint8_t last_ft;	// FT of its last block, 0: not seen yet
	bool started, done;
} ysf_wx_rx_t;

// One room of a list (ALL reply)
enum { YSF_WX_PAGE = 20 };

typedef struct {
	uint32_t id;		// 0..99999
	uint16_t users;		// 0xffff: not given
	char name[17];
} ysf_wx_room_t;

typedef struct {
	ysf_wx_room_t room[YSF_WX_PAGE];
	uint16_t total;		// rooms the node has
	uint16_t start;		// the first room's number in the node's list (1-based)
	uint8_t count;		// rows filled (room[0..count))
	bool partial;		// part of the reply was lost: some rows may be missing
} ysf_wx_list_t;

// The command's 20-byte unit. room: the room for a link, the 1-based start for ALL. The serial is skipped past a
// value whose checksum would equal the end marker (gateways find the end by scanning back for ETX): *serial is the
// one used
bool ysf_wx_request(uint8_t command, uint32_t room, uint8_t *serial, uint8_t out[YSF_WX_UNIT]);

// Provider task: one Data FR frame (NULL on sync loss). True when a reply ended: complete, or with units lost (see
// ysf_wx_rx_complete). Call ysf_wx_rx_reset before listening for a new reply
void ysf_wx_rx_reset(ysf_wx_rx_t *rx);
bool ysf_wx_rx_frame(ysf_wx_rx_t *rx, const ysf_rx_frame_t *f);
// Every unit of the ended reply came
bool ysf_wx_rx_complete(const ysf_wx_rx_t *rx);
// The ended reply's kind: YSF_WX_DX, YSF_WX_LINK (connect or disconnect), YSF_WX_ALL, 0: none or unknown
uint8_t ysf_wx_rx_kind(const ysf_wx_rx_t *rx);
// A DX or connect reply: false when incomplete or malformed
bool ysf_wx_parse_reply(const ysf_wx_rx_t *rx, ysf_wx_reply_t *reply);
// A list reply: the rows whose bytes all came (partial set when some did not). False: not a list, or its head lost
bool ysf_wx_parse_list(const ysf_wx_rx_t *rx, ysf_wx_list_t *list);

#endif
