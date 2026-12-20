// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// AIS messages (ais.h)
#include "ais/ais.h"
#include <string.h>

#define PART_CHARS	60u	// payload characters a sentence carries: 80 characters in all

uint32_t ais_bits(const uint8_t *m, size_t bytes, uint32_t at, uint8_t n)
{
	uint32_t v = 0;

	for (uint32_t i = at; i < at + n; i++) {
		v = v << 1 | (i / 8u < bytes ? (uint32_t)(m[i / 8u] >> (7u - i % 8u)) & 1u : 0u);
	}
	return v;
}

static int32_t sbits(const uint8_t *m, size_t bytes, uint32_t at, uint8_t n)
{
	uint32_t v = ais_bits(m, bytes, at, n), sign = 1u << (n - 1u);

	return (int32_t)(v ^ sign) - (int32_t)sign;
}

// Six-bit text: 0-31 are '@' to '_', 32-63 ' ' to '?'. '@' ends it; blanks at the end go
static bool text(const uint8_t *m, size_t bytes, uint32_t at, uint8_t chars, char *out)
{
	uint8_t n = 0;

	for (uint8_t i = 0; i < chars; i++) {
		uint8_t c = (uint8_t)ais_bits(m, bytes, at + 6u * i, 6);
		if (c == 0) {
			break;
		}
		out[n++] = (char)(c < 32u ? c + 64u : c);
	}
	while (n > 0 && out[n - 1u] == ' ') {
		n--;
	}
	out[n] = '\0';
	return n > 0;
}

// Longitude (28 bits) and latitude (27 bits after it) in 1/10000 minute; 181 and 91 degrees mean unknown
static void position(const uint8_t *m, size_t bytes, uint32_t at, ais_msg_t *o)
{
	int32_t lon = sbits(m, bytes, at, 28), lat = sbits(m, bytes, at + 28u, 27);

	if (lon < -108000000 || lon > 108000000 || lat < -54000000 || lat > 54000000) {
		return;
	}
	o->lon_e6 = (int32_t)((int64_t)lon * 5 / 3);
	o->lat_e6 = (int32_t)((int64_t)lat * 5 / 3);
	o->have |= AIS_HAVE_POS;
}

// Speed (10 bits), then from pos: position, course (12 bits), heading (9 bits)
static void motion(const uint8_t *m, size_t bytes, uint32_t speed, uint32_t pos, ais_msg_t *o)
{
	o->speed_x10 = (uint16_t)ais_bits(m, bytes, speed, 10);
	position(m, bytes, pos, o);
	o->course_x10 = (uint16_t)ais_bits(m, bytes, pos + 55u, 12);
	if (o->course_x10 > AIS_COURSE_NONE) {
		o->course_x10 = AIS_COURSE_NONE;
	}
	o->heading = (uint16_t)ais_bits(m, bytes, pos + 67u, 9);
	if (o->heading > 359u) {
		o->heading = AIS_HEADING_NONE;
	}
	o->have |= AIS_HAVE_MOTION;
}

bool ais_parse(const uint8_t *m, size_t bytes, ais_msg_t *o)
{
	uint32_t bits = (uint32_t)bytes * 8u;

	memset(o, 0, sizeof(*o));
	o->speed_x10 = AIS_SPEED_NONE;
	o->course_x10 = AIS_COURSE_NONE;
	o->heading = AIS_HEADING_NONE;
	o->type = (uint8_t)ais_bits(m, bytes, 0, 6);
	o->mmsi = ais_bits(m, bytes, 8, 30);
	if (bits < 40u || o->type < 1u || o->type > 27u || o->mmsi == 0 || o->mmsi > 999999999u) {
		return false;
	}
	switch (o->type) {
	case 1: case 2: case 3:		// position report, class A
		if (bits < 168u) {
			return false;
		}
		o->status = (uint8_t)ais_bits(m, bytes, 38, 4);
		o->have |= AIS_HAVE_STATUS;
		motion(m, bytes, 50, 61, o);
		break;
	case 4: case 11:		// base station
		if (bits < 168u) {
			return false;
		}
		position(m, bytes, 79, o);
		break;
	case 5:				// ship static and voyage data
		if (bits < 422u) {
			return false;
		}
		o->have |= text(m, bytes, 70, 7, o->call) ? AIS_HAVE_CALL : 0u;
		o->have |= text(m, bytes, 112, 20, o->name) ? AIS_HAVE_NAME : 0u;
		o->ship_type = (uint8_t)ais_bits(m, bytes, 232, 8);
		o->have |= AIS_HAVE_TYPE;
		o->have |= text(m, bytes, 302, 20, o->dest) ? AIS_HAVE_DEST : 0u;
		break;
	case 18: case 19:		// position report, class B; 19 adds the name
		if (bits < (o->type == 18u ? 168u : 312u)) {
			return false;
		}
		motion(m, bytes, 46, 57, o);
		if (o->type == 19u) {
			o->have |= text(m, bytes, 143, 20, o->name) ? AIS_HAVE_NAME : 0u;
			o->ship_type = (uint8_t)ais_bits(m, bytes, 263, 8);
			o->have |= AIS_HAVE_TYPE;
		}
		break;
	case 21:			// aid to navigation
		if (bits < 272u) {
			return false;
		}
		o->ship_type = (uint8_t)ais_bits(m, bytes, 38, 5);
		o->have |= AIS_HAVE_TYPE;
		o->have |= text(m, bytes, 43, 20, o->name) ? AIS_HAVE_NAME : 0u;
		position(m, bytes, 164, o);
		break;
	case 24:			// class B static data, parts A and B
		if (bits < 160u) {
			return false;
		}
		if (ais_bits(m, bytes, 38, 2) == 0) {
			o->have |= text(m, bytes, 40, 20, o->name) ? AIS_HAVE_NAME : 0u;
		} else {
			o->ship_type = (uint8_t)ais_bits(m, bytes, 40, 8);
			o->have |= AIS_HAVE_TYPE;
			o->have |= text(m, bytes, 90, 7, o->call) ? AIS_HAVE_CALL : 0u;
		}
		break;
	default:			// heard: the MMSI and the number only
		break;
	}
	return true;
}

size_t ais_sentence(const uint8_t *m, size_t bytes, char channel, uint8_t seq, uint8_t part, char out[AIS_SENTENCE_MAX])
{
	static const char hex[] = "0123456789ABCDEF";
	uint32_t chars = ((uint32_t)bytes * 8u + 5u) / 6u, parts = (chars + PART_CHARS - 1u) / PART_CHARS;
	size_t n = 0;

	if (bytes == 0 || parts > 9u || part >= parts) {
		return 0;
	}
	memcpy(out, "!AIVDM,", 7);
	n = 7;
	out[n++] = (char)('0' + parts);
	out[n++] = ',';
	out[n++] = (char)('1' + part);
	out[n++] = ',';
	if (parts > 1u) {
		out[n++] = (char)('0' + seq % 10u);
	}
	out[n++] = ',';
	out[n++] = channel;
	out[n++] = ',';
	for (uint32_t i = part * PART_CHARS; i < chars && i < (part + 1u) * PART_CHARS; i++) {
		uint8_t v = (uint8_t)ais_bits(m, bytes, 6u * i, 6);
		out[n++] = (char)(v < 40u ? v + 48u : v + 56u);
	}
	out[n++] = ',';
	out[n++] = (char)('0' + (part + 1u == parts ? chars * 6u - bytes * 8u : 0u));	// fill bits
	uint8_t sum = 0;
	for (size_t i = 1; i < n; i++) {
		sum ^= (uint8_t)out[i];
	}
	out[n++] = '*';
	out[n++] = hex[sum >> 4];
	out[n++] = hex[sum & 15u];
	out[n] = '\0';
	return n;
}
