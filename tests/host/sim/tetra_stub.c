// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// The TETRA receiver as radioCoreTetraTest needs it: whether it runs, for whom and where; no signal
#include "radio/radio_tetra.h"
#include "codeplug/codeplug_modes.h"
#include "air/air_session.h"

bool tet_on, tet_channel, tet_direct, tet_heard;
uint32_t tet_hz;
int16_t tet_level;

bool radio_tetra_fits(void) { return true; }
bool radio_tetra_take(channel_t *ch)
{
	if (!codeplug_kind_tetra(ch->kind))
		return false;
	ch->mode = RADIO_MODE_TETRA;
	ch->tx_hz = ch->rx_hz;
	ch->rx_only = true;
	return true;
}
bool radio_tetra_begin(void) { return tet_on = true; }
bool radio_tetra_channel(const channel_t *ch)
{
	if (tet_on)
		return false;		// the last one wasn't closed: the test sees the old frequency
	tet_direct = ch->kind == CODEPLUG_KIND_TETRA_DMO;
	tet_hz = ch->rx_hz;
	return tet_on = tet_channel = true;
}
void radio_tetra_end(void) { tet_on = tet_channel = false; }
bool radio_tetra_running(void) { return tet_on; }
bool radio_tetra_on_channel(void) { return tet_channel; }
bool radio_tetra_heard(void) { return tet_on && tet_heard; }
bool radio_tetra_streaming(void) { return false; }
uint32_t radio_tetra_hz(void) { return tet_hz; }
void radio_tetra_level(int16_t dbm) { tet_level = dbm; }
void radio_tetra_load(void) {}
void radio_tetra_power_off(void) {}

static bool yes(void) { return true; }
static bool no(void) { return false; }
static void nothing(void) {}
static uint8_t tx_idle(void) { return AIR_TX_IDLE; }
const radio_air_ops_t radio_tetra_air = { radio_tetra_on_channel, yes, no, no, nothing, nothing, tx_idle, nothing };
