// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// The digital voice modes' callsign (radio_callsign.h)
#include "config.h"
#if CONFIG_M17 || CONFIG_DSTAR || CONFIG_YSF	// the whole file
#include <string.h>
#include "radio/radio_callsign.h"
#include "settings/settings.h"
#include "hal_time.h"

void radio_callsign_stored(char out[RADIO_CALLSIGN_LEN + 1])
{
	const settings_t *st = settings_begin();

	out[0] = 0;
	if ((st->m17_can & SETTINGS_M17_STORED) != 0) {
		memcpy(out, st->m17_src, RADIO_CALLSIGN_LEN);
		out[RADIO_CALLSIGN_LEN] = 0;
	}
	settings_end(hal_millis());	// nothing changed: nothing to save
}

void radio_callsign(char out[CODEPLUG_NAME_LEN + 1])
{
	radio_callsign_stored(out);
	if (!out[0])
		codeplug_radio_name(out);
	for (char *p = out; *p; p++) {
		if (*p >= 'a' && *p <= 'z')
			*p = (char)(*p - 'a' + 'A');
	}
}

bool radio_callsign_set(const char *cs)
{
	char up[RADIO_CALLSIGN_LEN + 1];
	size_t n = strlen(cs);

	while (n > 0 && cs[n - 1] == ' ')
		n--;
	if (n > RADIO_CALLSIGN_LEN)
		return false;
	for (size_t i = 0; i < n; i++) {
		char c = cs[i] >= 'a' && cs[i] <= 'z' ? (char)(cs[i] - 'a' + 'A') : cs[i];

		if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-'))
			return false;
		up[i] = c;
	}
	up[n] = 0;
	settings_t *st = settings_begin();

	memset(st->m17_src, 0, sizeof st->m17_src);
	memcpy(st->m17_src, up, n);
	st->m17_can |= SETTINGS_M17_STORED;
	settings_end(hal_millis());
	return true;
}
#endif
