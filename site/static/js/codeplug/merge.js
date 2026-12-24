// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// One codeplug added to another (docs/spec/qdmr-yaml.md 5): the channels, zones, contacts, lists, APRS configurations
// and systems of a second model go after those of the first, which keeps every record it had and its general settings,
// VFOs and radio-wide mode records. A record the first already has is used instead of a copy, so adding a file twice
// adds nothing the second time. What doesn't fit is left out and counted.

import { LIMITS } from "./records.js";
import { MODE_LIMITS, identityKey, syncModes } from "./channelmodes.js";
import { empty, followListen } from "./model.js";
import { importQdmr } from "./qdmr.js";

const isObj = (x) => x !== null && typeof x === "object";

// A value as text to compare by: a record it refers to stands as its place in the model, not its contents
function print(x, ids) {
	return JSON.stringify(x, (k, v) => {
		if (k === "number" || k === "slot" || k === "raw" || k === "tagRaw" || k === "flagsRaw") return undefined;
		return k !== "" && isObj(v) && ids.has(v) ? `#${ids.get(v)}` : v;
	});
}

// Fields a channel has only when it is of a kind, or that say nothing on a plain one
const CHANNEL_IDLE = { kind: 0, system: null, tagTx: false, baseOwn: false, fallback: null, params: null };

// What an FM and a DMR channel don't use: a stored value there makes no difference
const FM_IDLE = { colorCode: 0, timeslot: 1, contact: null, rxList: null, dmrId: 0, dmo: false, roam: false, aliasTs1: 0, aliasTs2: 0, acceptBadCrc: false };
const DMR_IDLE = { bw: 12.5, rxTone: "", txTone: "", squelch: 0, toneBurst: false };

function channelPrint(c, ids) {
	const flat = { ...CHANNEL_IDLE, ...c, ...(c.kind ? {} : c.mode === "dmr" ? DMR_IDLE : FM_IDLE) };
	if (isObj(flat.fallback)) flat.fallback = flat.fallback.name;	// another channel, which may not be in yet
	return print(Object.fromEntries(Object.keys(flat).sort().map((k) => [k, flat[k] === undefined ? null : flat[k]])), ids);
}

// Numbers for the new records: after the last one in use when they all fit there, so they stay together and in order,
// else the free ones. A number something refers to without a record (kept as read) is not given out: the reference
// would start to mean the new record
function number(rows, fresh, max, dangling) {
	const taken = new Set([...rows.map((r) => r.number), ...dangling]);
	const last = Math.max(0, ...taken);
	let n = last + fresh.length <= max ? last : 0;
	for (const r of fresh) {
		do n++; while (taken.has(n));
		r.number = n;
	}
}

// Numbers up to max that can be given out
const room = (rows, max, dangling) => max - new Set([...rows.map((r) => r.number), ...dangling].filter((n) => n >= 1 && n <= max)).size;

// A name no record of the table has: "Name", "Name 2", "Name 3"
function freeName(name, rows) {
	const used = new Set(rows.map((r) => r.name));
	let out = name;
	for (let i = 2; used.has(out); i++) out = `${name.slice(0, LIMITS.name - String(i).length - 1).trimEnd()} ${i}`;
	return out;
}

// Whether a zone's name is base, or what freeName made of it
const sameName = (name, base) => {
	const m = / (\d+)$/.exec(name);
	return name === base || (!!m && name === `${base.slice(0, LIMITS.name - m[0].length).trimEnd()}${m[0]}`);
};

// Model add into model m (add is used up): {counts: records added by table, same: channels m already had, notes}
export function addModel(m, add) {
	const notes = [], counts = {};
	const to = new Map();	// add's record -> m's record, or null for one that didn't fit
	const map = (r) => (isObj(r) ? to.get(r) ?? null : null);
	const ids = new Map();
	const known = (r) => ids.has(r) || ids.set(r, ids.size);
	const refs = (list) => list.filter((n) => typeof n === "number" && n > 0);
	const users = [...m.channels, ...m.vfo.filter(Boolean)];

	// One table: key(record) finds the one m has; fresh(record) readies a new one
	const table = (name, max, dangling, key, fresh = () => {}) => {
		const rows = (m[name] ??= []), have = new Map(), left = [];
		for (const r of rows) {
			known(r);
			const k = key(r);
			if (!have.has(k)) have.set(k, r);
		}
		let free = room(rows, max, dangling), cut = 0;
		for (const r of add[name] ?? []) {
			fresh(r);
			const k = key(r), was = have.get(k);
			if (was) {
				to.set(r, was);
				continue;
			}
			if (free <= 0) {
				to.set(r, null);
				cut++;
				continue;
			}
			free--;
			known(r);
			have.set(k, r);
			to.set(r, r);
			left.push(r);
		}
		number(rows, left, max, dangling);
		m[name] = [...rows, ...left];
		counts[name] = left.length;
		if (cut) notes.push({ code: `no_room_${name}`, n: cut });
		return left;
	};

	table("contacts", LIMITS.contacts, refs([...users.map((c) => c.contact), ...m.rxLists.flatMap((l) => l.contacts)]),
		(c) => `${c.type}:${c.id}:${c.timeslot}`);
	table("dtmfContacts", LIMITS.dtmfContacts, [], (d) => d.code);
	const ownLists = m.rxLists.slice();
	const lists = table("rxLists", LIMITS.rxLists, refs(users.map((c) => c.rxList)), (l) => print(l.contacts, ids),
		(l) => (l.contacts = l.contacts.map(map).filter(Boolean)));
	for (const l of lists) {
		l.name = freeName(l.name, ownLists);
		ownLists.push(l);
	}
	table("aprs", LIMITS.aprs, refs(users.map((c) => c.aprs)), (a) => print(Object.fromEntries(Object.entries(a).sort()), ids));

	// Systems: the same network is the one m has, with its keys, sites and settings
	const systems = table("systems", MODE_LIMITS.systems, refs(m.channels.map((c) => c.system)), (s) => identityKey(s) ?? `${s.type}:${s.name}`);

	// Channels. A fallback names another channel, so it is set once all are in
	const falls = new Map();
	const channels = table("channels", LIMITS.channels, refs([...m.zones.flatMap((z) => z.channels), ...m.channels.map((c) => c.fallback), ...m.systems.map((s) => s.fallback)]),
		(c) => channelPrint(c, ids), (c) => {
			followListen(c);
			Object.assign(c, { contact: map(c.contact), rxList: map(c.rxList), aprs: map(c.aprs) });
			if (isObj(c.system)) c.system = map(c.system);
			if (isObj(c.fallback)) falls.set(c, c.fallback);
		});
	for (const c of channels) if (falls.has(c)) c.fallback = map(falls.get(c));
	for (const s of systems) s.fallback = map(s.fallback);

	// Zones: one m has under the name with the same channels is that one; another of the name gets a number after it
	const members = (z) => z.channels.map((c) => (isObj(c) ? ids.get(c) : `n${c}`)).join();
	let cut = 0;
	counts.zones = 0;
	for (const z of add.zones) {
		const all = z.channels.length;
		z.channels = z.channels.map(map).filter(Boolean);
		if (all && !z.channels.length) {
			cut++;
			continue;
		}
		const base = z.name;
		if (m.zones.some((x) => sameName(x.name, base) && members(x) === members(z))) continue;
		if (m.zones.length >= LIMITS.zones) {
			cut++;
			continue;
		}
		z.name = freeName(base, m.zones);
		z.slot = null;
		m.zones.push(z);
		counts.zones++;
	}
	if (cut) notes.push({ code: "no_room_zones", n: cut });
	syncModes(m);
	return { counts, same: add.channels.filter((c) => to.get(c) && to.get(c) !== c).length, notes };
}

// A qdmr YAML file added to model m: {counts, same, notes}, the notes of the import first. Throws QdmrError, with m
// as it was. The file's radio ID, name, boot text and hang times are not used
export function addQdmr(m, yamlText) {
	const add = empty();
	const { notes } = importQdmr(add, yamlText);
	const r = addModel(m, add);
	return { ...r, notes: [...notes, ...r.notes] };
}
