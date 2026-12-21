// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// TETRA channels (docs/spec/tetra.md, channel-modes.md 4): kind 13 direct mode (DMO), as in lyra XE1POC's fork, kind 14
// a network's carrier (TMO). Receive only, no system and no parameter block: the record's RX frequency is all there is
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
