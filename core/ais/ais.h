// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// AIS messages (ITU-R M.1371-5 annex 8; docs/spec/data9600.md 3) from the HDLC frames of fsk9600.h: positions of ships,
// base stations and aids to navigation, ship names and static data, and the AIVDM sentence other programs read.
// Receive only. No RTOS, no board.
#ifndef RFOUNDRY_AIS_H
#define RFOUNDRY_AIS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define AIS_CH_A_HZ		161975000u
#define AIS_CH_B_HZ		162025000u
#define AIS_NAME_MAX		20u
#define AIS_SPEED_NONE		1023u
#define AIS_COURSE_NONE		3600u
#define AIS_HEADING_NONE	511u
#define AIS_SENTENCE_MAX	83u	// with the NUL; IEC 61162-1's 82 characters, without CR LF

enum {	// ais_msg_t.have
	AIS_HAVE_POS = 1u << 0, AIS_HAVE_MOTION = 1u << 1, AIS_HAVE_NAME = 1u << 2, AIS_HAVE_CALL = 1u << 3,
	AIS_HAVE_TYPE = 1u << 4, AIS_HAVE_DEST = 1u << 5, AIS_HAVE_STATUS = 1u << 6,
};

typedef struct {
	uint8_t type;			// message number, 1-27
	uint32_t mmsi;
	uint8_t have;
	int32_t lat_e6, lon_e6;		// micro-degrees
	uint16_t speed_x10;		// knots x 10, AIS_SPEED_NONE unknown
	uint16_t course_x10;		// degrees x 10, AIS_COURSE_NONE unknown
	uint16_t heading;		// degrees, AIS_HEADING_NONE unknown
	uint8_t status;			// navigational status (types 1-3)
	uint8_t ship_type;		// types 5, 19, 24; an aid to navigation's type for 21
	char name[AIS_NAME_MAX + 1u];
	char call[8];
	char dest[AIS_NAME_MAX + 1u];
} ais_msg_t;

// Bits [at, at + n) of a message, most significant first, n <= 32; bits past the end read 0
uint32_t ais_bits(const uint8_t *m, size_t bytes, uint32_t at, uint8_t n);
// False when it is not a message (no MMSI, an unknown number, too short for its number's fields)
bool ais_parse(const uint8_t *m, size_t bytes, ais_msg_t *out);
// Sentence part (from 0) of a message as AIVDM, NUL terminated, no CR LF; channel 'A' or 'B'; seq 0-9 joins a longer
// message's parts. Returns its length, 0 past the last part
size_t ais_sentence(const uint8_t *m, size_t bytes, char channel, uint8_t seq, uint8_t part, char out[AIS_SENTENCE_MAX]);

#endif
