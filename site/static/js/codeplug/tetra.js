// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// TETRA memories (docs/spec/tetra.md "Memories"): records of the settings area, key 0x1E10 + slot, as
// core/tetra/tetra_mem.h stores them. In the model a memory is {number (the slot, from 1), name, hz, direct, filter,
// privateCalls, groups: [SSI]}.

import { decodeArea, getValue, setValue, deleteValue, dedupe, putArea } from "./kv.js";
import { u16, getName, putName, nameBytes } from "./fields.js";

export const TETRA_KEY = 0x1E10;
export const TETRA_LIMITS = { memories: 16, name: 12, groups: 32, ssi: 0xFFFFFF };
const VERSION = 1, HEAD = 19;

const u32 = (b, o) => u16(b, o) + u16(b, o + 2) * 0x10000;

// null: absent, or a record the radio wouldn't take either (tetra_mem_decode)
export function decodeMemory(v) {
	if (!v || v.length < HEAD || v[0] !== VERSION || v[18] > TETRA_LIMITS.groups || v.length < HEAD + 3 * v[18] || !u32(v, 2)) return null;
	const groups = [];
	for (let i = 0; i < v[18]; i++) {
		const g = v[HEAD + 3 * i] | (v[HEAD + 3 * i + 1] << 8) | (v[HEAD + 3 * i + 2] << 16);
		if (g) groups.push(g);
	}
	return { name: getName(v, 6, TETRA_LIMITS.name), hz: u32(v, 2), direct: (v[1] & 1) !== 0,
		filter: (v[1] & 2) !== 0 && groups.length > 0, privateCalls: (v[1] & 4) !== 0, groups };
}

export function encodeMemory(m) {
	const groups = m.groups.slice(0, TETRA_LIMITS.groups);
	const v = new Uint8Array(HEAD + 3 * groups.length);
	v[0] = VERSION;
	v[1] = (m.direct ? 1 : 0) | (m.filter ? 2 : 0) | (m.privateCalls ? 4 : 0);
	for (let i = 0; i < 4; i++) v[2 + i] = Math.floor(m.hz / 2 ** (8 * i)) & 0xFF;
	putName(v, 6, TETRA_LIMITS.name, m.name);
	for (let i = 6; i < 6 + TETRA_LIMITS.name; i++) if (v[i] === 0xFF) v[i] = 0;	// NUL padded, not 0xFF
	v[18] = groups.length;
	groups.forEach((g, i) => v.set([g & 0xFF, (g >>> 8) & 0xFF, g >>> 16], HEAD + 3 * i));
	return v;
}

const same = (a, b) => a.name === b.name && a.hz === b.hz && a.direct === b.direct && a.filter === b.filter
	&& a.privateCalls === b.privateCalls && a.groups.join() === b.groups.join();

export function decodeTetra(b) {
	const { entries } = decodeArea(b), out = [];
	for (let n = 1; n <= TETRA_LIMITS.memories; n++) {
		const m = decodeMemory(getValue(entries, TETRA_KEY + n - 1));
		if (m) out.push({ number: n, ...m });
	}
	return out;
}

// The area's entries with the model's memories: the same array when nothing changes. A record this editor can't read
// (a later version's) stays unless a memory takes its slot
export function tetraEntries(list, entries) {
	let out = entries;
	for (let n = 1; n <= TETRA_LIMITS.memories; n++) {
		const key = TETRA_KEY + n - 1, have = decodeMemory(getValue(out, key)), want = (list ?? []).find((m) => m.number === n);
		if (want ? have && same(have, want) : !have) continue;
		out = want ? setValue(out, key, encodeMemory(want)) : deleteValue(out, key);
	}
	return out;
}

export function encodeTetra(list, b) {
	const area = decodeArea(b);
	if (area.state === "newer") return;
	const entries = area.state === "valid" ? dedupe(area.entries) : [];
	const out = tetraEntries(list, entries);
	if (out !== entries) putArea(b, out);
}

// The groups as typed, numbers with anything between them: a list, or null when one isn't a group's number
export function parseGroups(text) {
	const out = [];
	for (const s of String(text ?? "").split(/[\s,;]+/).filter(Boolean)) {
		const n = Number(s);
		if (!/^\d+$/.test(s) || n < 1 || n > TETRA_LIMITS.ssi) return null;
		if (!out.includes(n)) out.push(n);
	}
	return out;
}

// The tab: with a radio that has TETRA, with none connected, or where the codeplug has memories
export const tetraShown = (m, features) => features === null || String(features).split(",").includes("TETRA") || (m.tetra ?? []).length > 0;

export function validateTetra(m, err, warn) {
	const list = m.tetra ?? [];
	if (list.length > TETRA_LIMITS.memories) err("tetra", null, null, "too_many", { max: TETRA_LIMITS.memories, count: list.length });
	for (const x of list) {
		if (!x.name) err("tetra", x, "name", "no_name");
		if (nameBytes(x.name) > TETRA_LIMITS.name) err("tetra", x, "name", "too_long", { max: TETRA_LIMITS.name });
		if (!(x.hz > 0 && x.hz < 1e9)) err("tetra", x, "rxHz", "bad_freq");
		if (x.groups.length > TETRA_LIMITS.groups) err("tetra", x, "groups", "too_many", { max: TETRA_LIMITS.groups, count: x.groups.length });
		if (x.filter && !x.groups.length) warn("tetra", x, "groups", "tetra_no_groups");
	}
}
