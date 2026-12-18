// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// The M17 mode module of the Codeplug Editor (docs/spec/m17.md, Channels): kind 7 on the channel-mode layer
// (channelmodes.js), lyra's layout. The channel holds its channel access number (CAN) and the destination; the source
// call sign is the radio's (Settings > M17 / D-STAR / YSF, else the radio name).

import { u8, grow } from "./modebytes.js";

export const CAN_MAX = 15, CALLSIGN_LEN = 9, DEST_ALL = "ALL";
// The M17 alphabet (base-40 addresses): letters, digits, '-', '/', '.' and space; lower case reads as upper case
const ALPHABET = /^[A-Za-z0-9\-/. ]*$/;
const isAll = (s) => !s || /^@?ALL$/i.test(s.trim());

function unpackCall(b, off) {
	let s = "";
	for (let i = 0; i < CALLSIGN_LEN; i++) {
		const c = u8(b, off + i);
		s += c >= 0x20 && c <= 0x7E ? String.fromCharCode(c) : " ";
	}
	return s.trim().toUpperCase();
}

function packCall(v, off, s) {
	const t = isAll(s) ? "" : s.trim().toUpperCase();
	for (let i = 0; i < CALLSIGN_LEN; i++) {
		const c = i < t.length ? t.charCodeAt(i) : 0x20;
		v[off + i] = c >= 0x20 && c <= 0x7E ? c : 0x20;
	}
}

// Byte 0 bits 0-3 the CAN (bits 4-7 kept), bytes 1-9 the destination: all spaces (or ALL) is broadcast
export function decodeConv(b) {
	const dest = unpackCall(b, 1);
	return { can: u8(b, 0) & CAN_MAX, dest: isAll(dest) ? DEST_ALL : dest };
}

export function encodeConv(p, prev = null) {
	const v = grow(prev, 1 + CALLSIGN_LEN);
	v[0] = (v[0] & ~CAN_MAX) | (p.can & CAN_MAX);
	packCall(v, 1, p.dest);
	return v;
}

export const m17CallValid = (s) => isAll(s) || (s.trim().length <= CALLSIGN_LEN && ALPHABET.test(s));

export const m17Kind = {
	id: 7,
	feature: "M17",
	systemType: null,
	contacts: false,
	ownFreqs: true,
	defaultTx: true,
	recordFields: [],
	flags: {},
	newParams: () => ({ can: 0, dest: DEST_ALL }),
	decode: decodeConv,
	encode: encodeConv,
	fields: () => [
		{ key: "can", label: "editor.m17.can", type: "int", min: 0, max: CAN_MAX, help: "editor.m17.can_help" },
		{ key: "dest", label: "editor.m17.dest", type: "text", blank: DEST_ALL, help: "editor.m17.dest_help" },
	],
	validate(c, p, problem) {
		if (!m17CallValid(p.dest ?? "")) problem.err("dest", "m17_call_chars");
	},
};
