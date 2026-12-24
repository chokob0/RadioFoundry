// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The NXDN mode module of the Codeplug Editor (docs/spec/nxdn-codeplug.md): kind 4 (conventional) on the channel-mode
// layer (channelmodes.js). Bytes to fields and back, and the fields the pages show, as data. Talk targets are the
// contact list's: a group contact is a group, a private one a unit.

import { u8, u16, put16, grow, hex, unhex } from "./modebytes.js";
import { AES_KEY_BYTES, randomAesKey } from "./mode_aes.js";

export const RAN_MAX = 63, TX_RAN_SET = 0x80, TX_RAN_DEFAULT = 1, RATE_4800 = 0x04, DPMR = 0x08;
const SCRAMBLER = 1, AES = 3, SEED_MAX = 32767;
const ALGORITHMS = [[SCRAMBLER, "editor.nxdn.scrambler"], [AES, "editor.nxdn.aes256"]];
// A transmit key as the channel form's list names it: the key ID, an AES one's 768 up (each cipher has its own IDs)
const keyChoice = (cipher, id) => (cipher === AES ? (AES << 8) | id : id);
const hasKey = (c, p) => (c.system?.trafficKeys ?? []).some((k) => k.id === p.txKeyId && (k.algorithm ?? SCRAMBLER) === (p.txCipher ?? SCRAMBLER));
export const UNIT_MAX = 65519, ID_ALL = 0xFFFF;

// The TX RAN a block that leaves it unset sends: the RX RAN, RAN 1 when that is every RAN (0)
const txDefault = (rx) => (rx !== 0 ? rx : TX_RAN_DEFAULT);

// A group is 1 to 65535 and a unit 1 to 65519: a contact out of range calls group 1 (2)
function targetRange(c, problem) {
	const t = c.contact && typeof c.contact === "object" ? c.contact : null;
	if (t && t.type === "group" && t.id > 0xFFFF) problem.warn("contact", "nxdn_group_range");
	if (t && t.type === "private" && t.id > UNIT_MAX) problem.warn("contact", "nxdn_unit_range", { max: UNIT_MAX });
}

// --- Conventional channel (2) ---

export function decodeConv(b) {
	const f = u8(b, 0);
	let rx = u8(b, 1);
	if (rx > RAN_MAX) rx = 0;
	const t = u8(b, 2);
	return {
		rate9600: (f & (RATE_4800 | DPMR)) === 0,
		...(f & DPMR ? { dpmr: true } : {}),
		squelch: (f & 3) === 1 ? 1 : 0,
		rxRan: rx,
		...(b?.length >= 5 && u8(b, 3) === SCRAMBLER ? { txKeyId: u8(b, 4) } : {}),
		...(b?.length >= 5 && u8(b, 3) === AES ? { txCipher: AES, txKeyId: u8(b, 4) } : {}),
		txRan: (t & 0xC0) === TX_RAN_SET ? t & RAN_MAX : txDefault(rx),
	};
}

export function encodeConv(p, prev = null) {
	const v = grow(prev, p.txKeyId != null ? 5 : 3);
	const rx = p.rxRan >= 0 && p.rxRan <= RAN_MAX ? p.rxRan : 0;
	// dPMR is on NXDN 4800's modulation: that bit too, so a firmware without dPMR reads it as NXDN 4800
	v[0] = (v[0] & ~15) | (p.squelch === 1 ? 1 : 0) | (p.dpmr ? DPMR | RATE_4800 : p.rate9600 ? 0 : RATE_4800);
	v[1] = rx;
	v[2] = p.txRan === txDefault(rx) ? 0 : TX_RAN_SET | (p.txRan & RAN_MAX);
	if (p.txKeyId != null) {
		v[3] = p.txCipher ?? SCRAMBLER;
		v[4] = p.txKeyId;
	} else if (v.length >= 5 && (v[3] === SCRAMBLER || v[3] === AES)) {
		v.fill(0, 3, 5);
	}
	return v;
}

// The radio-wide record (1): {unitId: 0 = the radio's DMR ID where it fits, else 1}
export function decodeUnit(b) {
	const id = b && b.length >= 2 ? u16(b, 0) : 0;
	return { unitId: id >= 1 && id <= UNIT_MAX ? id : 0 };
}

// The unit ID a radio with this DMR ID uses when the record leaves it unset (1)
export const unitFallback = (dmrId) => (dmrId >= 1 && dmrId <= UNIT_MAX ? dmrId : 1);

const ranField = (key, label, extra) => ({ key, label, type: "int", min: 0, max: RAN_MAX, ...extra });

// dPMR uses none of these
const nxdnOnly = (p) => !p.dpmr;

export const nxdnKind = {
	id: 4,
	feature: "NXDN",
	systemType: 4,
	optionalSystem: true,
	txKeyOptions(c) {
		return (c.system?.trafficKeys ?? []).map(({ id, algorithm }) => keyChoice(algorithm, id)).sort((a, b) => a - b);
	},
	txKeyLabel: (choice, t) => `${choice & 0xFF} · ${t(choice >> 8 === AES ? "editor.nxdn.aes256" : "editor.nxdn.scrambler")}`,
	txKeyValue: (p) => (p?.txKeyId == null ? null : keyChoice(p.txCipher, p.txKeyId)),
	setTxKey(p, choice) {
		const { txCipher, txKeyId, ...params } = p;
		if (choice == null) return params;
		return { ...params, txKeyId: choice & 0xFF, ...(choice >> 8 ? { txCipher: choice >> 8 } : {}) };
	},
	contacts: true,
	ownFreqs: true,
	defaultTx: true,
	recordFields: ["contact", "dmrId"],
	flags: {},
	// in the params only when set: the traffic key the channel transmits with, its cipher when not the scrambler, dPMR
	optionalParams: ["txKeyId", "txCipher", "dpmr"],
	newParams: () => ({ rate9600: true, squelch: 0, rxRan: 0, txRan: TX_RAN_DEFAULT }),
	decode: decodeConv,
	encode: encodeConv,
	fields: () => [
		{ key: "rate9600", label: "editor.nxdn.rate", show: nxdnOnly, type: "select", options: () => [[true, "editor.nxdn.rate9600"], [false, "editor.nxdn.rate4800"]] },
		{ key: "dpmr", label: "editor.nxdn.dpmr", type: "bool", help: "editor.nxdn.dpmr_help" },
		{ key: "squelch", label: "editor.nxdn.squelch", show: nxdnOnly, type: "select", options: () => [[0, "editor.nxdn.squelch0"], [1, "editor.nxdn.squelch1"]] },
		ranField("rxRan", "editor.nxdn.rx_ran", { help: "editor.nxdn.ran_any", show: nxdnOnly }),
		// blank: the RX RAN, RAN 1 when that is every RAN
		ranField("txRan", "editor.nxdn.tx_ran", { blank: (p) => txDefault(p.rxRan), show: nxdnOnly }),
	],
	// a transmit key picked: the channel transmits scrambled or encrypted (Clear: not)
	encryptsTx: (c, p) => p?.txKeyId != null,
	validate(c, p, problem) {
		if (!p?.dpmr) targetRange(c, problem);
		if (p?.txKeyId != null && !hasKey(c, p))
			problem.err("txKeyId", "nxdn_missing_tx_key");
		if (p?.dpmr) {		// 7-digit IDs, and AES-256 the only encryption
			if (p.txKeyId != null && p.txCipher !== AES) problem.err("txKeyId", "dpmr_aes_only");
			return;
		}
		if (c.dmrId > UNIT_MAX) problem.warn("dmrId", "nxdn_unit_range", { max: UNIT_MAX });
	},
	settings: {
		key: "nxdn",
		decode: decodeUnit,
		encode: (s, prev) => {
			if (!s.unitId) return null;
			const v = grow(prev, 2);
			put16(v, 0, s.unitId);
			return v;
		},
		fields: [{ key: "unitId", label: "editor.nxdn.unit_id", type: "int", min: 0, max: UNIT_MAX, blank: 0, help: "editor.nxdn.unit_id_help" }],
		validate() {},
	},
};

export const nxdnSystem = {
	id: 4,
	label: "editor.nxdn.system_type",
	idLen: 0,
	conventional: true,
	ownIdMax: UNIT_MAX,
	defaultTx: true,
	classes: [],
	newFields: () => ({}),
	decode: () => ({}),
	encode: (_, prev) => grow(prev, 0),
	fields: () => [],
	identity: () => "",
	ownedKeys: () => [],
	validate() {},
	traffic: {
		max: 2 * (RAN_MAX + 1),
		labels: { show: "editor.nxdn.show_keys" },
		defaults: { algorithm: SCRAMBLER },
		// each cipher has its own key IDs
		identity: (k) => keyChoice(k.algorithm, k.id),
		columns: [
			{ key: "id", label: "editor.nxdn.key_id", type: "int", min: 0, max: RAN_MAX },
			{ key: "algorithm", label: "editor.nxdn.algorithm", type: "select", options: () => ALGORITHMS },
			{ label: "editor.nxdn.key_material", forRow: (row) => (row.algorithm === AES
				? { key: "key", label: "editor.aes.key", type: "hexbytes", bytes: AES_KEY_BYTES, secret: true, generate: () => randomAesKey() }
				: { key: "seed", label: "editor.nxdn.seed", type: "int", min: 1, max: SEED_MAX, secret: true }) },
		],
		decode(v) {
			if (v.length === 5 + AES_KEY_BYTES && v[1] === AES && u16(v, 2) <= RAN_MAX)
				return { id: u16(v, 2), algorithm: AES, key: hex(v.subarray(5)), flags: v[4] };
			if (v.length !== 7 || v[1] !== SCRAMBLER) return null;
			const id = u16(v, 2), seed = u16(v, 5);
			return id <= RAN_MAX && seed >= 1 && seed <= SEED_MAX ? { id, seed, flags: v[4] } : null;
		},
		encode(system, { id, algorithm = SCRAMBLER, seed, key, flags = 0 }) {
			if (algorithm === AES) {
				const bytes = unhex(key);
				if (bytes?.length !== AES_KEY_BYTES || !Number.isInteger(id) || id < 0 || id > RAN_MAX) throw new Error("bad AES key");
				const r = new Uint8Array(5 + AES_KEY_BYTES);
				r.set([system, AES, id, 0, flags]);
				r.set(bytes, 5);
				return r;
			}
			const v = Uint8Array.of(system, SCRAMBLER, 0, 0, flags, 0, 0);
			put16(v, 2, id);
			put16(v, 5, seed);
			return v;
		},
	},
};
