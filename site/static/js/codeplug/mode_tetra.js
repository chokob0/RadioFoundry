// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// TETRA channels (docs/spec/tetra.md, channel-modes.md 4): kind 13 direct mode (DMO), as in lyra XE1POC's fork, kind 14
// a network's carrier (TMO). Receive only, no system and no parameter block: the record's RX frequency is all there is.
// System type 14: a network's air interface encryption keys, by its MCC and MNC (docs/spec/tetra.md, "Air interface
// encryption"): the radio takes them for any cell of that network, from a channel, a memory or Tools > TETRA
import { grow, hex, unhex, u16, put16 } from "./modebytes.js";

export const TETRA_SYSTEM = 14, TETRA_KEY_BYTES = 10;
const RECORD_LEN = 5 + TETRA_KEY_BYTES;
const tetraKind = (id) => ({
	id,
	feature: "TETRA",
	systemType: null,
	contacts: false,
	ownFreqs: true,
	defaultTx: false,
	recordFields: [],
	flags: {},
	newParams: () => ({}),
	decode: () => ({}),
	encode: () => new Uint8Array(0),
	fields: () => [],
	validate() {},
});

export const tetraDmoKind = tetraKind(13);
export const tetraTmoKind = tetraKind(14);

// Traffic key record: system, algorithm (1 TEA1, 2 TEA2, 3 TEA3), key ID 0, flags, the 10 key bytes (the cell's SCK or
// CCK). One key a cipher: the table's id is the cipher
export const tetraSystem = {
	id: TETRA_SYSTEM, feature: "TETRA", idLen: 4, conventional: true, defaultTx: false,
	newFields: () => ({ mcc: 0, mnc: 0 }),
	decode: (v) => ({ mcc: u16(v, 0) & 0x3FF, mnc: u16(v, 2) & 0x3FFF }),
	encode: (p, prev) => {
		const v = grow(prev, 4);
		put16(v, 0, p.mcc);
		put16(v, 2, p.mnc);
		return v;
	},
	identity: (p) => `${p.mcc}/${p.mnc}`,
	classes: [], ownedKeys: () => [],
	fields: () => [
		{ key: "mcc", label: "editor.tetra.mcc", type: "int", min: 0, max: 1023 },
		{ key: "mnc", label: "editor.tetra.mnc", type: "int", min: 0, max: 16383 },
	],
	validate() {},
	traffic: {
		max: 3,
		labels: { title: "editor.tetra.keys", add: "editor.tetra.add", show: "editor.tetra.show_keys" },
		columns: [
			{ key: "id", label: "editor.tetra.cipher", type: "int", min: 1, max: 3 },
			{ key: "key", label: "editor.tetra.key", type: "hexbytes", bytes: TETRA_KEY_BYTES, secret: true },
		],
		decode(v) {
			if (v.length !== RECORD_LEN || v[1] < 1 || v[1] > 3 || u16(v, 2) !== 0) return null;
			return { id: v[1], key: hex(v.subarray(5)), flags: v[4] };
		},
		encode(system, { id, key, flags = 0 }) {
			const bytes = unhex(key);
			if (bytes?.length !== TETRA_KEY_BYTES || !Number.isInteger(id) || id < 1 || id > 3)
				throw new Error("Invalid TETRA key");
			const v = new Uint8Array(RECORD_LEN);
			v.set([system, id, 0, 0, flags]);
			v.set(bytes, 5);
			return v;
		},
	},
};
