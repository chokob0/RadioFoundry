// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// M17 channels in the codeplug (docs/spec/m17.md, Channels): the parameter block of a channel of kind 7, lyra's layout
// (her fork), so a codeplug moves between the two firmwares. Bytes in, values out. Built with CONFIG_M17
#ifndef M17_CODEPLUG_H
#define M17_CODEPLUG_H

#include <stdbool.h>
#include <stdint.h>
#include "codeplug/codeplug.h"
#include "m17/m17.h"

#define M17_CP_CONV_LEN		10u	// byte 0 bits 0-3 CAN, bits 4-7 0 (kept); bytes 1-9 the destination
#define M17_CP_CAN_MASK		0x0Fu
#define M17_DEST_ALL		"@ALL"	// broadcast: a blank destination, or "ALL" (lyra's editor writes it so)

typedef struct {
	uint8_t can;				// channel access number, 0-15
	char dest[M17_CALLSIGN_CHARS + 1];	// NUL-terminated, upper case; M17_DEST_ALL when blank
} m17_conv_t;

// len bytes of a block (a short one, or none, takes the defaults: CAN 0, broadcast); never fails
void m17_conv_decode(const uint8_t *b, int len, m17_conv_t *out);
// The block of c: false when the destination is not M17 base-40 (letters, digits, space, - / .), up to 9 characters
bool m17_conv_encode(const m17_conv_t *c, uint8_t out[M17_CP_CONV_LEN]);
// Channel number's block from its tag (read by codeplug_channel): false when it isn't a live M17 channel
bool m17_conv_load(uint16_t number, const channel_t *ch, m17_conv_t *out);
// Write ch at number as an M17 channel with conv's block (channel-modes.md 2.4): the safe stand-in (DMR, receive
// only) and the tag, transmit allowed unless ch is receive only
bool m17_conv_save(uint16_t number, const channel_t *ch, const m17_conv_t *conv);

#endif
