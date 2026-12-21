// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// TETRA voice needs ETSI's speech codebooks, which are in no image (docs/spec/tetra.md, "Voice"): the user downloads the
// archive from ETSI and this page copies its numbers into the room the image keeps for them, on this computer. Nothing
// is sent anywhere. The filled block stays in this browser, so the next update needs no file. The same rules as
// tools/tetra_tables.py; the layout is tetra_tables_t's (core/tetra/tetra_acelp.h).

import { concat, crc32, le32, sha256, u32le } from "./bytes.js";
import { unzip } from "./zip.js";
import { getBlob, putBlob } from "./codecsave.js";
import { h, t, notice, filePicker, button, panel } from "./dom.js";

export const URL_ETSI = "https://www.etsi.org/deliver/etsi_en/300300_300399/30039502/01.03.03_60/en_30039502v010303p0.zip";
// The archives whose tables are known to be the right ones, V1.3.1 and V1.3.3 (both hold the same)
export const KNOWN = ["1fe18c4773c8ccb52ef23ca5b4a0b0841b38d54ddd5d9c7d86eb8b060f132f39",
	"06fa7611fc92d46a2c0fb173aa3e007dc80a0c3f03b94eb8ed181c9b7e5f3034"];
const MAGIC = 0x54545443, VERSION = 1, HEAD = 16, STORE = "tetra-tables";
const TABLES = [["C-CODE/CLSP_334.TAB", "dico1_clsp", 256 * 3], ["C-CODE/CLSP_334.TAB", "dico2_clsp", 512 * 3],
	["C-CODE/CLSP_334.TAB", "dico3_clsp", 512 * 4], ["C-CODE/ENER_QUA.TAB", "t_qua_ener", 64 * 2]];
export const BODY = 2 * TABLES.reduce((a, [, , n]) => a + n, 0);

export class TablesError extends Error {}

// The numbers of `static Word16 name[...] = { ... };`, each a literal or a product of two ("16231 * 2")
export function parse(text, name, count) {
	const m = new RegExp(`\\b${name}\\s*\\[[^\\]]*\\]\\s*=\\s*\\{([^}]*)\\}\\s*;`).exec(text.replace(/\/\*[\s\S]*?\*\//g, " "));
	const out = (m ? m[1].split(",") : []).map((e) => e.trim()).filter(Boolean).map((e) => {
		const p = /^(-?\d+)(?:\s*\*\s*(\d+))?$/.exec(e);
		return p ? Number(p[1]) * Number(p[2] || 1) : NaN;
	});
	if (out.length !== count || !out.every((v) => v >= -32768 && v <= 32767)) throw new TablesError(`${name}: not ${count} 16-bit numbers`);
	return out;
}

export function pack(body) {
	return concat(le32(MAGIC), le32(VERSION), le32(body.length), le32(crc32(body)), body);
}

// The block from the archive's members (Map name -> bytes)
export function blockFrom(members) {
	const body = new Uint8Array(BODY), v = new DataView(body.buffer);
	let at = 0;
	for (const [file, name, n] of TABLES) {
		if (!members.get(file)) throw new TablesError(`${file} is not in the archive`);
		for (const x of parse(new TextDecoder("latin1").decode(members.get(file)), name, n)) {
			v.setInt16(at, x, true);
			at += 2;
		}
	}
	return pack(body);
}

export async function fromArchive(bytes) {
	if (!KNOWN.includes(await sha256(bytes))) throw new TablesError(t("flash.tetra.unknown"));
	return blockFrom(await unzip(bytes));
}

const whole = (b) => b.length === HEAD + BODY && u32le(b, 0) === MAGIC && u32le(b, 4) === VERSION && u32le(b, 8) === BODY
	&& u32le(b, 12) === crc32(b.subarray(HEAD));

// Where an image keeps them: {at, filled}; null where it has no room (no TETRA in the build)
export function room(image) {
	const found = [];
	for (let at = 0; at + HEAD + BODY <= image.length; at += 4) {
		if (u32le(image, at) !== MAGIC || u32le(image, at + 4) !== VERSION || u32le(image, at + 8) !== BODY) continue;
		const b = image.subarray(at, at + HEAD + BODY);
		if (whole(b)) found.push({ at, filled: true });
		else if (b.subarray(HEAD).every((x) => x === 0xFF)) found.push({ at, filled: false });
	}
	return found.length === 1 ? found[0] : null;
}

export function merge(image, block) {
	const r = room(image);
	if (!r) throw new TablesError("the image has no room for the tables");
	if (!whole(block)) throw new TablesError("damaged tables");
	const out = image.slice();
	out.set(block, r.at);
	return out;
}

// A firmware record (app.js S.firmware) with the tables this browser keeps. fw.tetra: "filled", "empty", "skipped" (the
// user goes on without them) or absent (no room). fw.plain: the image as downloaded, which its manifest describes
export async function withTables(fw, saved = () => getBlob(STORE)) {
	const r = room(fw.image);
	if (!r) return fw;
	if (r.filled) return { ...fw, tetra: "filled" };
	const block = await saved();
	return block && whole(block) ? { ...fw, image: merge(fw.image, block), plain: fw.image, tetra: "filled" } : { ...fw, tetra: "empty" };
}

// What the install step shows of them: nothing without room, a line when filled, and without them how to go back and add
// them. use(fw): the record to go on with
export function tablesNotice(fw, use) {
	if (fw.tetra === "filled") return h("p", { class: "small muted" }, t("flash.tetra.filled"));
	if (fw.tetra !== "skipped") return null;
	return h("div", { class: "notice info" }, h("p", {}, t("flash.tetra.skipped")),
		button(t("flash.tetra.add"), () => use({ ...fw, tetra: "empty" }), { quiet: true }));
}

// Before the install step, for an image with room and no tables: their file, or on without the voice. As a notice beside
// the install button it was missed. {view, skip: the step's button}; null when there is nothing to ask
export function tablesStep(fw, use) {
	if (fw.tetra !== "empty") return null;
	const status = h("div");
	let left = false;		// a file still being read when the step was left changes nothing
	const go = (next) => {
		if (left) return;
		left = true;
		use(next);
	};
	const view = panel(t("flash.tetra.title"), h("p", {}, t("flash.tetra.text")),
		h("p", {}, h("a", { href: URL_ETSI, target: "_blank", rel: "noopener" }, t("flash.tetra.get"))),
		filePicker(t("flash.tetra.pick"), ".zip", async (f) => {
			try {
				const block = await fromArchive(f.data);
				if (left) return;
				await putBlob(STORE, block);
				go({ ...fw, image: merge(fw.image, block), plain: fw.image, tetra: "filled" });
			} catch (e) {
				status.replaceChildren(notice(e.message || String(e), "bad"));
			}
		}), status);
	return { view, skip: button(t("flash.tetra.skip"), () => go({ ...fw, tetra: "skipped" })) };
}
