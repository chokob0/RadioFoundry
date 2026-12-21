// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// TETRA memories in the codeplug editor (static/js/codeplug/tetra.js), against the bytes core/tetra/tetra_mem.c writes

import { test } from "node:test";
import assert from "node:assert/strict";

import { decode, encode, empty, remove, validate } from "../static/js/codeplug/model.js";
import { decodeArea, getValue, setValue, putArea } from "../static/js/codeplug/kv.js";
import { decodeMemory, encodeMemory, parseGroups, tetraShown, TETRA_KEY } from "../static/js/codeplug/tetra.js";
import { History } from "../static/js/editor/undo.js";

const hex = (b) => Buffer.from(b).toString("hex");
const MEM = { name: "Base", hz: 390725000, direct: false, filter: true, privateCalls: true, groups: [2020, 16777215] };
const BYTES = "010688fd491742617365000000000000000002e40700ffffff";	// tetra_mem_encode() of the same memory

test("a memory's bytes are the radio's", () => {
	assert.equal(hex(encodeMemory(MEM)), BYTES);
	assert.deepEqual(decodeMemory(Uint8Array.from(Buffer.from(BYTES, "hex"))), MEM);
	assert.equal(decodeMemory(new Uint8Array(19)), null);
});

test("memories go through the codeplug, each in its slot, and leave the other keys alone", () => {
	const m = empty();
	m.general.callEndTone = true;
	m.tetra.push({ number: 1, ...MEM }, { number: 16, name: "DMO", hz: 433500000, direct: true, filter: false, privateCalls: false, groups: [] });
	const img = encode(m);
	const back = decode(img);
	assert.deepEqual(back.tetra, m.tetra);
	assert.equal(back.general.callEndTone, true);
	assert.equal(getValue(decodeArea(img.bytes).entries, TETRA_KEY + 15).length, 19);
	assert.deepEqual(encode(back).bytes, img.bytes);	// nothing changed, nothing written
	remove(back, "tetra", [back.tetra[0]]);
	const less = decode(encode(back));
	assert.deepEqual(less.tetra.map((x) => x.number), [16]);
	assert.equal(less.general.callEndTone, true);
});

test("a record of a later version stays", () => {
	const m = empty(), b = m.base.bytes.slice();
	putArea(b, setValue([], TETRA_KEY + 2, Uint8Array.of(9, 1, 2, 3)));
	m.base.bytes.set(b);
	m.tetra = [{ number: 1, ...MEM }];
	assert.equal(hex(getValue(decodeArea(encode(m).bytes).entries, TETRA_KEY + 2)), "09010203");
});

test("groups as typed, problems, the tab and undo", () => {
	assert.deepEqual(parseGroups("2020\n10201, 2020;7"), [2020, 10201, 7]);
	assert.equal(parseGroups("12a"), null);
	assert.equal(parseGroups("16777216"), null);
	const m = empty();
	m.tetra = [{ number: 1, ...MEM, name: "", hz: 0, groups: [] }];
	assert.deepEqual(validate(m).filter((x) => x.table === "tetra").map((x) => x.code), ["no_name", "bad_freq", "tetra_no_groups"]);
	assert.equal(tetraShown(empty(), "FM,DMR"), false);
	assert.equal(tetraShown(empty(), "FM,TETRA"), true);
	assert.equal(tetraShown(m, "FM"), true);
	const hist = new History();
	hist.record(m);
	m.tetra[0].groups.push(5);
	hist.undo(m);
	assert.deepEqual(m.tetra[0].groups, []);
});

test("sixteen full memories fit the settings area", () => {
	const m = empty();
	for (let n = 1; n <= 16; n++) m.tetra.push({ number: n, ...MEM, groups: Array.from({ length: 32 }, (_, i) => i + 1) });
	assert.equal(validate(m).filter((x) => x.level === "error").length, 0);
	assert.equal(decode(encode(m)).tetra.length, 16);
});
