// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// What this platform lends M17 while it runs (radio_m17.h): the DMR codec's state block, idle with the DMR stack
// stopped (vocoder.c lend; its next call builds its state again). Codec2 keeps part of its state there, the rest in
// M17_VOICE_ARENA (platform.mk sets it for what this lends)
#include "config.h"
#if CONFIG_M17	// the whole file
#include <string.h>
#include "board.h"
#include "radio/radio_m17.h"

void radio_m17_lend(m17_voice_region_t out[M17_VOICE_REGIONS])
{
	memset(out, 0, M17_VOICE_REGIONS * sizeof(*out));
#if CONFIG_DMR
	if (board.vocoder != NULL && board.vocoder->lend != NULL) {
		size_t len = 0;

		out[0].base = board.vocoder->lend(&len);
		out[0].size = out[0].base != NULL ? len : 0;
	}
#endif
}

#endif	// CONFIG_M17
