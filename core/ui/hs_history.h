// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The hotspot screen's list of recent callers, newest first, made from the hotspot's view (hotspot_get_view()) noted
// on each UI tick. No RTOS calls and no drawing, so it runs in the host tests.
#ifndef RFOUNDRY_HS_HISTORY_H
#define RFOUNDRY_HS_HISTORY_H

#include "config.h"

#if CONFIG_HOTSPOT_HISTORY
#include <stdint.h>
#include <stdbool.h>
#include "hotspot/hotspot.h"

// Rows for the display: on a small one, whose radios have the least RAM, no more than fit
#if defined(GFX_MAX_ROWS) && GFX_MAX_ROWS <= 128
#define HS_HISTORY_MAX	5
#else
#define HS_HISTORY_MAX	10
#endif

typedef struct {
#if CONFIG_HOTSPOT_YSF
	char call[YSF_CALLSIGN_LEN + 1];	// a YSF caller's callsign; "" for DMR
#endif
	uint32_t id;			// a DMR caller's ID; 0 for YSF
#if CONFIG_HOTSPOT_YSF
	bool ysf;
#endif
	bool net;			// last heard from the network (else from RF)
	bool live;			// on the air at the last note
	uint32_t ms;			// last heard: the last note while live, else when added
} hs_history_entry_t;

typedef struct hs_history {
	hs_history_entry_t e[HS_HISTORY_MAX];
	uint8_t n;
} hs_history_t;			// all zero is an empty list

// Adds the view's caller at the top, or moves an earlier entry there while its call is on the air. Every other entry
// is taken off the air.
void hs_history_note(hs_history_t *h, const hotspot_view_t *v, uint32_t now_ms);
uint8_t hs_history_count(const hs_history_t *h);
const hs_history_entry_t *hs_history_get(const hs_history_t *h, uint8_t i);	// 0 = newest; NULL past the end
#endif

#endif
