// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// qdmr YAML in the Codeplug Editor: Save offers the codeplug as a qdmr YAML file, and Open File takes one. An import
// replaces the channels, zones, contacts, lists and APRS configurations, or adds the file's to them when the codeplug
// open has any and the user picks so, as one undoable change; what neither side can hold is listed afterwards.

import { register } from "./extensions.js";
import { importQdmr, exportQdmr, QdmrError } from "../codeplug/qdmr.js";
import { addQdmr } from "../codeplug/merge.js";
import { datedName } from "./files.js";

register({
	saveItems(api) {
		return [[api.t("editor.qdmr.save"), () => save(api)]];
	},

	async openText(f, name, api) {
		if (f.kind !== "yaml") return false;
		const m = api.model;
		if (m.channels.length || m.zones.length || m.contacts.length) ask(api, name, f.text);
		else open(api, name, f.text);
		return true;
	},
});

function save(api) {
	const { text, notes } = exportQdmr(api.model);
	api.download(`${datedName(api.fileName)}.yaml`, new TextEncoder().encode(text));
	if (notes.length) report(api, api.t("editor.qdmr.saved_title"), api.t("editor.qdmr.saved_notes"), notes);
}

// Replace the codeplug open, or add the file to it
function ask(api, name, text) {
	const { h, t } = api, m = api.model;
	const d = api.dialog(t("editor.qdmr.ask_title", { name }), [
		h("p", {}, t("editor.qdmr.ask_text", { channels: m.channels.length, zones: m.zones.length })),
		h("ul", {}, h("li", {}, t("editor.qdmr.ask_add")), h("li", {}, t("editor.qdmr.ask_replace"))),
	], t("editor.qdmr.add"), (close) => {
		close();
		add(api, name, text);
	});
	d.querySelector(".confirm-actions").lastChild.before(api.button(t("editor.qdmr.replace"), () => {
		d.close();
		open(api, name, text);
	}));
}

function add(api, name, text) {
	const { t } = api;
	const r = run(api, name, t("editor.qdmr.add_undo", { name }), () => addQdmr(api.model, text));
	if (!r) return;
	const c = r.counts;
	const said = t("editor.qdmr.added", { name, channels: c.channels, zones: c.zones, contacts: c.contacts + c.dtmfContacts, lists: c.rxLists, aprs: c.aprs });
	api.say(r.same ? `${said} ${t("editor.qdmr.added_same", { n: r.same })}` : said, r.notes.length ? "warn" : "ok");
	if (r.notes.length) report(api, t("editor.qdmr.report_title", { name }), t("editor.qdmr.import_notes"), r.notes, true);
}

function open(api, name, text) {
	const { t } = api;
	const result = run(api, name, t("editor.qdmr.undo", { name }), () => importQdmr(api.model, text));
	if (!result) return;
	const c = result.counts;
	api.say(t("editor.qdmr.imported", { name, channels: c.channels, zones: c.zones, contacts: c.contacts + c.dtmfContacts, lists: c.rxLists, aprs: c.aprs }),
		result.notes.length ? "warn" : "ok");
	if (result.notes.length) report(api, t("editor.qdmr.report_title", { name }), t("editor.qdmr.import_notes"), result.notes, true);
}

// fn as one undoable change; null, with the reason said, for a file that can't be read
function run(api, name, label, fn) {
	let result = null, error = null;
	api.change(label, () => {
		try {
			result = fn();
		} catch (e) {
			if (!(e instanceof QdmrError)) throw e;
			error = e;
			return false;
		}
	});
	if (error) api.say(api.t(`editor.qdmr.err.${error.code}`, { name, ...error.params }), "bad");
	return error ? null : result;
}

function report(api, title, lead, notes, undo = false) {
	const { h, t } = api;
	const body = [h("p", {}, lead), h("ul", {}, ...notes.map((x) => h("li", {}, t(`editor.qdmr.note.${x.code}`, { n: x.n }))))];
	if (undo) body.push(h("p", { class: "small muted" }, t("editor.qdmr.undo_hint")));
	api.dialog(title, body, null, null, () => {}, { cancel: t("editor.close") });
}
