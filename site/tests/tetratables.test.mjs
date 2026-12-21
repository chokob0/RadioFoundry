// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// TETRA voice's tables into an image (flasher/tetratables.js), with made-up tables: ETSI's are in no repository.
// RFOUNDRY_ETSI_ZIP=<ETSI's archive> also checks the real one against tools/tetra_tables.py

import { test } from "node:test";
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { concat, filled, le32 } from "../static/js/flasher/bytes.js";
import { BODY, blockFrom, fromArchive, merge, pack, parse, room, tablesNotice, tablesStep, withTables } from "../static/js/flasher/tetratables.js";

const TOOL = new URL("../../tools/tetra_tables.py", import.meta.url).pathname;
const empty = concat(le32(0x54545443), le32(1), le32(BODY), le32(0xFFFFFFFF), filled(BODY));
const image = concat(filled(400, 0x11), empty, filled(100, 0x22));
const block = pack(Uint8Array.from({ length: BODY }, (_, i) => i * 7));

test("the numbers of a table", () => {
	assert.deepEqual(parse("static Word16 t[4] = { 1, -2, /* 9, */ 3 * 2,\n 4 };", "t", 4), [1, -2, 6, 4]);
	assert.throws(() => parse("static Word16 t[2] = { 1, x };", "t", 2));
	assert.throws(() => parse("static Word16 t[2] = { 1 };", "t", 2));
	assert.throws(() => parse("", "t", 2));
	const list = (n, k) => `static Word16 ${n}[${k}] = { ${Array.from({ length: k }, (_, i) => i - 5).join(", ")} };\n`;
	const enc = new TextEncoder();
	const b = blockFrom(new Map([["C-CODE/CLSP_334.TAB", enc.encode(list("dico1_clsp", 768) + list("dico2_clsp", 1536) + list("dico3_clsp", 2048))],
		["C-CODE/ENER_QUA.TAB", enc.encode(list("t_qua_ener", 128))]]));
	assert.equal(b.length, 8976);
	assert.equal(new DataView(b.buffer).getInt16(16, true), -5);
});

test("an image's room: empty, filled, filled again, none, two", () => {
	assert.deepEqual(room(image), { at: 400, filled: false });
	const out = merge(image, block);
	assert.deepEqual(room(out), { at: 400, filled: true });
	assert.deepEqual(out, concat(filled(400, 0x11), block, filled(100, 0x22)));
	assert.deepEqual(merge(out, block), out);
	assert.equal(room(filled(20000, 0x11)), null);
	assert.equal(room(concat(image, empty)), null);
	assert.throws(() => merge(filled(400, 0x11), block));
	const bad = block.slice();
	bad[500] ^= 1;
	assert.throws(() => merge(image, bad));
});

test("the same image as tools/tetra_tables.py's", () => {
	const py = `import sys; sys.path.insert(0, sys.argv[1]); import tetra_tables as t
i, b = (open(p, "rb").read() for p in sys.argv[2:4]); open(sys.argv[4], "wb").write(t.merge(i, b))`;
	const dir = mkdtempSync(join(tmpdir(), "tetra-"));
	try {
		writeFileSync(join(dir, "i"), image);
		writeFileSync(join(dir, "b"), block);
		execFileSync("python3", ["-c", py, join(TOOL, ".."), join(dir, "i"), join(dir, "b"), join(dir, "o")]);
		assert.deepEqual(new Uint8Array(readFileSync(join(dir, "o"))), merge(image, block));
		if (process.env.RFOUNDRY_ETSI_ZIP) {
			execFileSync("python3", [TOOL, process.env.RFOUNDRY_ETSI_ZIP, "-o", join(dir, "t")]);
			return fromArchive(new Uint8Array(readFileSync(process.env.RFOUNDRY_ETSI_ZIP)))
				.then((b) => assert.deepEqual(b, new Uint8Array(readFileSync(join(dir, "t")))))
				.finally(() => rmSync(dir, { recursive: true }));
		}
	} finally {
		if (!process.env.RFOUNDRY_ETSI_ZIP) rmSync(dir, { recursive: true });
	}
});

test("a firmware record: with the browser's tables, without, and a build without TETRA", async () => {
	const fw = { image, source: "x" };
	const got = await withTables(fw, async () => block);
	assert.equal(got.tetra, "filled");
	assert.equal(got.plain, image);	// the manual kit's manifest describes this one
	assert.deepEqual(got.image, merge(image, block));
	assert.equal((await withTables(fw, async () => null)).tetra, "empty");
	assert.equal((await withTables(fw, async () => filled(10))).tetra, "empty");
	assert.equal((await withTables({ image: got.image }, async () => null)).tetra, "filled");
	const other = { image: filled(20000, 0x11) };
	assert.equal(await withTables(other, async () => block), other);
});

test("another file is refused", () => assert.rejects(fromArchive(filled(100))));

test("the step before the install one: the voice's file, or on without it", async () => {
	class El {
		constructor(tag) { this.tagName = tag.toUpperCase(); this.children = []; this.on = {}; this.attrs = {}; this.isConnected = true; }
		append(...c) { this.children.push(...c); }
		replaceChildren(...c) { this.children = c; }
		setAttribute(k, v) { this.attrs[k] = v; }
		addEventListener(k, f) { this.on[k] = f; }
		all() { return [this, ...this.children.flatMap((c) => (c instanceof El ? c.all() : []))]; }
	}
	globalThis.Node = El;
	globalThis.document = { createElement: (x) => new El(x), createTextNode: (x) => x, getElementById: () => null };
	const fw = { image, source: "x", tetra: "empty" };
	assert.equal(tablesStep({ image }, () => {}), null);		// no room for them
	assert.equal(tablesStep({ ...fw, tetra: "filled" }, () => {}), null);
	const got = [];
	const step = tablesStep(fw, (x) => got.push(x));
	assert.ok(step.view.all().some((e) => e.tagName === "INPUT"));
	assert.ok(step.view.all().some((e) => e.attrs.href?.startsWith("https://www.etsi.org/")));
	step.skip.on.click();
	step.skip.on.click();
	assert.equal(got.length, 1);
	assert.equal(got[0].tetra, "skipped");
	assert.equal(got[0].image, image);
	assert.equal(tablesStep(got[0], () => {}), null);		// asked once
	const back = [];
	tablesNotice(got[0], (x) => back.push(x)).all().find((e) => e.tagName === "BUTTON").on.click();
	assert.equal(back[0].tetra, "empty");				// and still possible from the install step
	assert.equal(tablesNotice(fw, () => {}), null);
});
