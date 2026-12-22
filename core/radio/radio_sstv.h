// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// SSTV receive on the radio (CONFIG_SSTV, docs/spec/sstv.md): while Tools > SSTV is open and the radio receives FM,
// the FM receive audio (fm_rx_audio.h; APRS gives it up meanwhile) feeds the decoder (core/sstv). The radio keeps
// receiving as before: the channel, the speaker and PTT are untouched. The decoder and its picture live in the air
// modes' idle memory (radio_air_mem.h), let go before the radio tunes to anything but FM.
#ifndef RADIO_SSTV_H
#define RADIO_SSTV_H

#include <stdbool.h>
#include <stdint.h>
#include "sstv/sstv.h"

typedef enum {
	SSTV_WHY_OK,
	SSTV_WHY_NOT_FM,	// the channel isn't FM, or the radio transmits
	SSTV_WHY_NO_MEM,	// a digital mode holds the memory, or the build has none to lend
	SSTV_WHY_NO_AUDIO,	// the board has no way to sample FM receive audio, or another user holds it
} sstv_why_t;

typedef struct {
	bool running;
	uint8_t why;		// sstv_why_t
	uint8_t state;		// sstv_state_t
	uint8_t last_vis;	// 0xFF none yet
	const char *mode;	// "" before the first picture
	uint16_t lines_done, lines;
	uint16_t w, h;
	uint16_t hz;		// the audio's frequency now
	uint16_t pictures;
	uint32_t rows;		// changes when there is more to draw
} sstv_view_t;

// The radio task: each poll, whether it receives FM now
void radio_sstv_service(bool fm_rx);
// Let go of the audio and the memory at once (before a tune away from FM)
void radio_sstv_release(void);
// The UI wants it: APRS receive gives up the audio meanwhile
bool radio_sstv_wanted(void);
bool radio_sstv_listening(void);

// The UI's task (ui_svc.h declares them too)
void ui_svc_sstv_run(bool on);		// while its screen is open
bool ui_svc_sstv_view(sstv_view_t *v);
bool ui_svc_sstv_row(uint16_t y, uint8_t *out, uint16_t max);	// RGB332, w pixels
void ui_svc_sstv_rearm(void);		// end the picture coming in, listen for the next

#endif
