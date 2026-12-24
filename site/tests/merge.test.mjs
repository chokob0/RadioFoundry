// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// One codeplug added to another (static/js/codeplug/merge.js)

import { test } from "node:test";
import assert from "node:assert/strict";
import { decode, encode, empty, newChannel, newContact, numberAll } from "../static/js/codeplug/model.js";
import { exportQdmr, QdmrError } from "../static/js/codeplug/qdmr.js";
import { addQdmr } from "../static/js/codeplug/merge.js";
import { newSystem, setKind } from "../static/js/codeplug/channelmodes.js";
import { KINDS, SYSTEM_TYPES } from "../static/js/codeplug/modes.js";
import { LIMITS } from "../static/js/codeplug/records.js";

// a user's codeplug: made-up names and IDs
function mine() {
	const m = empty();
	Object.assign(m.general, { dmrId: 9990567, radioName: "Q0TST" });
	const tg = newContact({ name: "My TG 9", id: 9 }), other = newContact({ name: "TG 91", id: 91 });
	m.contacts.push(tg, other);
	const l = { number: null, name: "Local", contacts: [tg] };
	m.rxLists.push(l);
	const a = newChannel({ name: "Repeater", rxHz: 439562500, txHz: 431962500, mode: "dmr", contact: tg, rxList: l });
	const b = newChannel({ name: "Simplex" });
	m.channels.push(a, b);
	m.zones.push({ name: "Home", channels: [a, b], slot: null });
	numberAll(m);
	return decode(encode(m));
}

// what is added: a contact the user has under another name, a list of the same name with other members
function part() {
	const m = empty();
	Object.assign(m.general, { dmrId: 9990654, radioName: "OTHER", bootLine1: "Other" });
	const tg = newContact({ name: "TG 9", id: 9 }), n = newContact({ name: "TG 214", id: 214 });
	m.contacts.push(n, tg);
	const l = { number: null, name: "Local", contacts: [n, tg] };
	m.rxLists.push(l);
	const a = newChannel({ name: "Hill", rxHz: 438000000, txHz: 430400000, mode: "dmr", contact: tg, rxList: l });
	const b = newChannel({ name: "Tower", rxHz: 118100000, txHz: 118100000, rxOnly: true });
	m.channels.push(a, b);
	m.zones.push({ name: "Home", channels: [b, a], slot: null }, { name: "Air", channels: [b], slot: null });
	return m;
}

const yaml = (m) => (numberAll(m), exportQdmr(m).text);
const again = (m) => decode(encode(m));

test("add: the user's records and settings stay, the file's go after them", () => {
	const m = mine(), was = JSON.stringify([m.general, m.channels, m.vfo]);
	const r = addQdmr(m, yaml(part()));
	assert.equal(JSON.stringify([m.general, m.channels.slice(0, 2), m.vfo]), was);
	assert.deepEqual(r.counts, { contacts: 1, dtmfContacts: 0, rxLists: 1, aprs: 0, systems: 0, channels: 2, zones: 2 });
	assert.deepEqual(r.notes, []);
	const w = again(m);
	assert.deepEqual(w.channels.map((c) => [c.number, c.name]), [[1, "Repeater"], [2, "Simplex"], [3, "Hill"], [4, "Tower"]]);
	assert.deepEqual(w.contacts.map((c) => c.name), ["My TG 9", "TG 91", "TG 214"]);
	assert.equal(w.channels[2].contact, w.contacts[0]);
	assert.deepEqual(w.rxLists.map((l) => [l.name, l.contacts.map((c) => c.id)]), [["Local", [9]], ["Local 2", [214, 9]]]);
	assert.equal(w.channels[2].rxList, w.rxLists[1]);
	assert.deepEqual(w.zones.map((z) => [z.name, z.channels.map((c) => c.name)]),
		[["Home", ["Repeater", "Simplex"]], ["Home 2", ["Tower", "Hill"]], ["Air", ["Tower"]]]);
	assert.equal(w.channels[3].rxOnly, true);
});

test("add: the same file again, also after a write and a read, adds nothing", () => {
	let m = mine();
	const y = yaml(part());
	addQdmr(m, y);
	m = again(m);
	const bytes = encode(m).bytes;
	const r = addQdmr(m, y);
	assert.deepEqual(Object.values(r.counts), [0, 0, 0, 0, 0, 0, 0]);
	assert.equal(r.same, 2);
	assert.deepEqual(encode(m).bytes, bytes);
});

test("add: a codeplug added to itself is unchanged", () => {
	const m = mine();
	const r = addQdmr(m, yaml(mine()));
	assert.deepEqual(Object.values(r.counts), [0, 0, 0, 0, 0, 0, 0]);
});

test("add: systems and channel modes; a system the user has keeps its keys", () => {
	for (const row of SYSTEM_TYPES) {
		const kind = KINDS.find((k) => k.module.systemType === row.id);
		if (!kind) continue;
		const make = () => {
			const m = empty(), s = newSystem(m, row.id, "Net"), fb = newChannel({ name: "Back" }), c = newChannel({ name: "Trunk", rxHz: 440000000, txHz: 440000000 });
			m.systems.push(s);
			m.channels.push(fb, c);
			setKind(m, c, kind.id);
			c.system = s;
			c.fallback = fb;
			numberAll(m);
			return m;
		};
		const m = mine();
		assert.equal(addQdmr(m, yaml(make())).counts.systems, 1, row.short);
		const [c] = m.channels.slice(-1);
		assert.equal(c.kind, kind.id);
		assert.equal(c.system, m.systems[0]);
		assert.equal(c.fallback, m.channels.find((x) => x.name === "Back"));
		m.systems[0].secret = { mark: 1 };
		const r = addQdmr(m, yaml(make()));
		assert.deepEqual([r.counts.systems, r.counts.channels, r.same], [0, 0, 2], row.short);
		assert.deepEqual(m.systems[0].secret, { mark: 1 });
	}
});

test("add: what doesn't fit is left out and counted", () => {
	const m = mine();
	while (m.channels.length < LIMITS.channels - 1) m.channels.push(newChannel({ name: `C${m.channels.length}` }));
	while (m.zones.length < LIMITS.zones - 1) m.zones.push({ name: `Z${m.zones.length}`, channels: [m.channels[0]], slot: null });
	numberAll(m);
	const r = addQdmr(m, yaml(part()));
	assert.equal(m.channels.length, LIMITS.channels);
	assert.equal(new Set(m.channels.map((c) => c.number)).size, LIMITS.channels);
	assert.equal(m.zones.length, LIMITS.zones);
	assert.deepEqual(r.notes, [{ code: "no_room_channels", n: 1 }, { code: "no_room_zones", n: 1 }]);
	assert.deepEqual(m.zones.at(-1).channels.map((c) => c.name), ["Hill"]);
});

test("add: a number a zone or channel refers to without a record isn't given to a new one", () => {
	const m = mine();
	m.zones[0].channels.push(3);
	m.channels[1].contact = 3;
	addQdmr(m, yaml(part()));
	assert.deepEqual(m.channels.map((c) => c.number), [1, 2, 4, 5]);
	assert.deepEqual(m.contacts.map((c) => c.number), [1, 2, 4]);
});

test("add: a file that can't be read leaves the codeplug as it was", () => {
	const m = mine(), was = encode(m).bytes;
	assert.throws(() => addQdmr(m, "a: 1\n"), QdmrError);
	assert.deepEqual(encode(m).bytes, was);
});
