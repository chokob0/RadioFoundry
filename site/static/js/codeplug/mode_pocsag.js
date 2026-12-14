// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// POCSAG paging channels (docs/spec/pocsag.md, channel-modes.md 4, kind 12): no system and no parameter block. The
// stand-in record's DMR ID is the RIC (0: every page heard); the tag's TX flag lets the radio send pages written in its
// message composer, simplex on the receive frequency
export const pocsagKind = {
	id: 12,
	feature: "POCSAG",
	contacts: false,
	ownFreqs: true,
	defaultTx: false,
	recordFields: ["dmrId"],
	flags: {},
	newParams: () => ({}),
	decode: () => ({}),
	encode: () => new Uint8Array(0),
	fields: () => [],
	validate(c, p, problem) {
		if (Number.isInteger(c.dmrId) && c.dmrId > 0x1FFFFF) problem.err("dmrId", "mode_pocsag_ric");
	},
};
