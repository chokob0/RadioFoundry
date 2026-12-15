// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// The station's callsign for the digital voice modes that carry one (M17, D-STAR, YSF): one setting for all of them
// (settings_t m17_src, kept with SETTINGS_M17_STORED in m17_can; the name is M17's, the first mode that had it), else
// the codeplug's radio name. Each mode checks it against its own rules when it transmits.
#ifndef RADIO_CALLSIGN_H
#define RADIO_CALLSIGN_H

#include <stdbool.h>
#include "codeplug/codeplug.h"

#define RADIO_CALLSIGN_LEN	9u	// what the setting holds

// The callsign in force: the setting, else the radio name; upper case, NUL-terminated (any task)
void radio_callsign(char out[CODEPLUG_NAME_LEN + 1]);
// The setting alone, "" when none (any task)
void radio_callsign_stored(char out[RADIO_CALLSIGN_LEN + 1]);
// Store the setting: up to RADIO_CALLSIGN_LEN letters, digits, '/' or '-' (lower case taken as upper case); "" clears
// it, so the radio name is used. False: not a callsign, nothing stored. Builds with M17 change it through M17's
// settings instead (radio_m17_set_settings), which keep a copy
bool radio_callsign_set(const char *cs);

#endif
