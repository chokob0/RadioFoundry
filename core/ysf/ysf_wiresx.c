// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// WIRES-X Data FR layout and command codes interoperate with YSFGateway
// (g4klx/YSFClients, YSFGateway/WiresX.cpp).
#include <string.h>
#include "ysf_wiresx.h"

#define WX_ETX 0x03u

static uint8_t checksum(const uint8_t *data, unsigned len)
{
	uint8_t sum = 0;

	for (unsigned i = 0; i < len; i++)
		sum += data[i];
	return sum;
}

// Request layouts as YSFGateway reads them: DX and disconnect the code alone, connect the room's five digits from byte
// 5, ALL "01" then the 1-based start's three digits from byte 5, the rest spaces up to the end marker at 15
bool ysf_wx_request(uint8_t command, uint32_t room, uint8_t *serial, uint8_t out[YSF_WX_UNIT])
{
	static const uint8_t codes[] = {
		[YSF_WX_DX] = 0x71, [YSF_WX_LINK] = 0x23, [YSF_WX_UNLINK] = 0x2a, [YSF_WX_ALL] = 0x66,
	};

	if (command < YSF_WX_DX || command > YSF_WX_ALL ||
	    (command == YSF_WX_LINK && room > YSF_WX_ID_MAX) ||
	    (command == YSF_WX_ALL && (room < 1 || room > 999)))
		return false;
	for (unsigned tries = 0; tries < 2; tries++) {
		memset(out, ' ', YSF_WX_UNIT);
		out[0] = *serial;
		out[1] = 0x5d;
		out[2] = codes[command];
		out[3] = 0x5f;
		unsigned end = 4;

		if (command == YSF_WX_LINK) {
			uint32_t r = room;

			for (unsigned i = 10; i > 5; r /= 10)
				out[--i] = (uint8_t)('0' + r % 10);
			end = 10;
		} else if (command == YSF_WX_ALL) {
			out[5] = '0';
			out[6] = '1';
			out[7] = (uint8_t)('0' + room / 100);
			out[8] = (uint8_t)('0' + room / 10 % 10);
			out[9] = (uint8_t)('0' + room % 10);
			end = 15;
		}
		out[end] = WX_ETX;
		out[end + 1] = checksum(out, end + 1);
		// A checksum equal to ETX hides the real end from a gateway scanning back: the next serial adds one
		if (out[end + 1] != WX_ETX)
			return true;
		(*serial)++;
	}
	return true;	// not reached: one more in the serial always moves the sum off ETX
}

static bool read_id(const uint8_t *in, uint32_t *out)
{
	uint32_t id = 0;

	for (unsigned i = 0; i < 5; i++) {
		if (in[i] < '0' || in[i] > '9')
			return false;
		id = id * 10 + (uint32_t)(in[i] - '0');
	}
	*out = id;
	return true;
}

static bool read_num(const uint8_t *in, unsigned n, uint16_t *out)
{
	uint16_t v = 0;
	bool any = false;

	for (unsigned i = 0; i < n; i++) {
		if (in[i] == ' ' && !any)
			continue;
		if (in[i] < '0' || in[i] > '9')
			return false;
		v = (uint16_t)(v * 10u + (in[i] - '0'));
		any = true;
	}
	*out = v;
	return any;
}

static void read_text(char *out, const uint8_t *in, unsigned len)
{
	while (len && (in[len - 1] == ' ' || in[len - 1] == 0))
		len--;
	for (unsigned i = 0; i < len; i++)
		out[i] = in[i] >= ' ' && in[i] <= '~' ? (char)in[i] : '?';
	out[len] = '\0';
}

// ── Assembly. Unit u of block bn: FN1 DCH-2 (u 0), FN f DCH-1 / DCH-2 (u 2f-3 / 2f-2). Block 0 holds 260 bytes, the
// others 259: their FN1 unit starts with a filler byte ──
static unsigned unit_at(unsigned bn, unsigned u, unsigned *len)
{
	unsigned base = bn == 0 ? 0 : 260 + (bn - 1) * 259;
	unsigned first = bn == 0 ? 20 : 19;

	*len = u == 0 ? first : 20;
	return u == 0 ? base : base + first + (u - 1) * 20;
}

void ysf_wx_rx_reset(ysf_wx_rx_t *rx)
{
	rx->have = 0;
	rx->bt = 0xff;
	rx->last_ft = 0;
	rx->started = false;
	rx->done = false;
	memset(rx->data, ' ', sizeof rx->data);
}

static void put_unit(ysf_wx_rx_t *rx, unsigned bn, unsigned u, const uint8_t *src)
{
	unsigned len, at = unit_at(bn, u, &len);

	if (at + len > YSF_WX_DATA_MAX)
		return;
	memcpy(rx->data + at, len == 20 ? src : src + 1, len);
	rx->have |= 1ull << (bn * YSF_WX_BLOCK_UNITS + u);
}

bool ysf_wx_rx_frame(ysf_wx_rx_t *rx, const ysf_rx_frame_t *f)
{
	if (rx->done)
		return false;
	if (f == NULL) {
		// Sync lost: a reply under way ends with what came
		if (!rx->started)
			return false;
		rx->done = true;
		return true;
	}
	const ysf_fich *h = &f->fich;

	if (h->dt != YSF_DT_DATA_FR)
		return false;
	if (h->fi == YSF_FI_HEADER) {
		// A new burst. The gateway repeats nothing, but a node can send the header more than once
		if (rx->started && rx->have) {
			rx->done = true;
			return true;
		}
		return false;
	}
	if (h->fi == YSF_FI_TERMINATOR) {
		if (!rx->started)
			return false;
		rx->done = true;
		return true;
	}
	if (h->fi != YSF_FI_COMMUNICATION || h->fn == 0 || h->fn > h->ft || h->bn > h->bt ||
	    h->bt >= YSF_WX_BLOCKS || !f->dch_ok)
		return false;
	uint8_t dch_ok = f->dch_ok;

	if (rx->started && h->bt != rx->bt) {
		// Another reply: what was in hand is lost
		ysf_wx_rx_reset(rx);
	}
	rx->started = true;
	rx->bt = h->bt;
	if (h->bn == h->bt)
		rx->last_ft = h->ft;
	if (h->fn == 1) {
		if (dch_ok & 2u)
			put_unit(rx, h->bn, 0, f->dch2);
	} else {
		unsigned u = 2u * h->fn - 3u;

		if (dch_ok & 1u)
			put_unit(rx, h->bn, u, f->dch);
		if (dch_ok & 2u)
			put_unit(rx, h->bn, u + 1, f->dch2);
	}
	if (h->bn == h->bt && h->fn == h->ft) {
		rx->done = true;
		return true;
	}
	return false;
}

// Bytes of the reply as sent: up to the end of the last block's last frame. 0: the last block never seen
static unsigned reply_len(const ysf_wx_rx_t *rx, unsigned *units)
{
	if (rx->bt == 0xff || rx->last_ft == 0)
		return 0;
	unsigned last_u = 2u * rx->last_ft - 2u, len, at = unit_at(rx->bt, last_u, &len);

	*units = rx->bt * YSF_WX_BLOCK_UNITS + last_u + 1;
	return at + len;
}

static bool have_range(const ysf_wx_rx_t *rx, unsigned from, unsigned to)
{
	for (unsigned bn = 0; bn < YSF_WX_BLOCKS; bn++) {
		for (unsigned u = 0; u < YSF_WX_BLOCK_UNITS; u++) {
			unsigned len, at = unit_at(bn, u, &len);

			if (at < to && at + len > from && !(rx->have & (1ull << (bn * YSF_WX_BLOCK_UNITS + u))))
				return false;
		}
	}
	return true;
}

bool ysf_wx_rx_complete(const ysf_wx_rx_t *rx)
{
	unsigned units = 0;

	if (!rx->done || reply_len(rx, &units) == 0)
		return false;
	for (unsigned bn = 0; bn <= rx->bt; bn++) {
		unsigned n = bn < rx->bt ? YSF_WX_BLOCK_UNITS : 2u * rx->last_ft - 1u;

		for (unsigned u = 0; u < n; u++) {
			if (!(rx->have & (1ull << (bn * YSF_WX_BLOCK_UNITS + u))))
				return false;
		}
	}
	return true;
}

uint8_t ysf_wx_rx_kind(const ysf_wx_rx_t *rx)
{
	const uint8_t *d = rx->data;

	if (!rx->done || !(rx->have & 1ull) || d[1] != 0x5d || d[3] != 0x5f || d[4] != 0x26)
		return 0;
	switch (d[2]) {
	case 0x51: return YSF_WX_DX;
	case 0x41: return YSF_WX_LINK;
	case 0x46: return YSF_WX_ALL;
	default: return 0;
	}
}

// The end marker and checksum. Unused bytes after the checksum can be zero or spaces. Search every candidate in
// bounds since the checksum itself can equal ETX
static bool checked(const uint8_t *data, unsigned len, unsigned min_end)
{
	for (unsigned end = len - 2; end >= min_end; end--) {
		if (data[end] == WX_ETX && checksum(data, end + 1) == data[end + 1])
			return true;
		if (data[end + 1] != ' ' && data[end + 1] != 0 && data[end] != WX_ETX)
			return false;
	}
	return false;
}

bool ysf_wx_parse_reply(const ysf_wx_rx_t *rx, ysf_wx_reply_t *reply)
{
	const uint8_t *data = rx->data;
	unsigned units, len = reply_len(rx, &units);
	uint8_t kind = ysf_wx_rx_kind(rx);

	if ((kind != YSF_WX_DX && kind != YSF_WX_LINK) || !ysf_wx_rx_complete(rx) || len < 38 ||
	    !checked(data, len, 36) || data[35] < '0' || data[35] > '3')
		return false;
	memset(reply, 0, sizeof(*reply));
	if (!read_id(data + 5, &reply->node_id))
		return false;
	reply->command = kind;
	reply->status = (uint8_t)(data[35] - '0');
	if (reply->status == YSF_WX_LINKED) {
		if (len < 59 || !read_id(data + 36, &reply->room))
			return false;
		read_text(reply->name, data + 41, sizeof(reply->name) - 1);
	}
	read_text(reply->node, data + 10, sizeof(reply->node) - 1);
	return true;
}

// ALL reply (YSFGateway): "21" (or "02" a search, "01" none found) at 5, the node's ID and callsign, the page size and
// the total as digits at 22..27, CR. Then rows of 50 bytes from 29: a kind digit, the room's ID (5), name (16), users
// (3), 10 spaces, description (14), CR. Rows past the last room are spaces
#define WX_LIST_ROWS	29u
#define WX_ROW		50u

bool ysf_wx_parse_list(const ysf_wx_rx_t *rx, ysf_wx_list_t *list)
{
	const uint8_t *d = rx->data;
	unsigned units = 0, len = reply_len(rx, &units);

	memset(list, 0, sizeof *list);
	if (ysf_wx_rx_kind(rx) != YSF_WX_ALL || !have_range(rx, 0, WX_LIST_ROWS))
		return false;
	bool complete = ysf_wx_rx_complete(rx) && checked(d, len, WX_LIST_ROWS);
	uint16_t total = 0;

	if (d[5] == '0' && d[6] == '1') {		// a search that found nothing
		list->partial = !complete;
		return true;
	}
	// The total: the last three digits before the CR (an ALL reply "020ttt", a search "1" "20" "ttt")
	if (d[28] != 0x0d || !read_num(d + 25, 3, &total))
		return false;
	list->total = total;
	list->partial = !complete;
	for (unsigned r = 0; r < YSF_WX_PAGE; r++) {
		unsigned at = WX_LIST_ROWS + r * WX_ROW;

		if (at + WX_ROW > YSF_WX_DATA_MAX)
			break;
		if (!have_range(rx, at, at + WX_ROW)) {
			list->partial = true;
			continue;
		}
		const uint8_t *row = d + at;
		ysf_wx_room_t *room = &list->room[list->count];

		if (row[0] == ' ' || !read_id(row + 1, &room->id))
			continue;	// past the last room
		read_text(room->name, row + 6, 16);
		if (!read_num(row + 22, 3, &room->users))
			room->users = 0xffff;
		list->count++;
	}
	return true;
}
