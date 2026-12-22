// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// SSTV receive on the radio (radio_sstv.h)
#include "config.h"
#if CONFIG_SSTV
#include <string.h>
#include "FreeRTOS.h"
#include "semphr.h"
#include "radio/fm_rx_audio.h"
#include "radio/radio_air_mem.h"
#include "radio/radio_sstv.h"

#if RADIO_AIR_MEM
_Static_assert(((sizeof(sstv_t) + 7u) & ~7u) + 120u * 90u <= RADIO_AIR_TOOL_BYTES, "the block holds the smaller picture");
#endif

static SemaphoreHandle_t lock;
static volatile bool want;
static bool running;
static uint8_t why = SSTV_WHY_NOT_FM;
static sstv_t *dec;			// in the air modes' idle memory while running, then NULL

static void take(void)
{
	if (lock != NULL)
		xSemaphoreTake(lock, portMAX_DELAY);
}

static void give(void)
{
	if (lock != NULL)
		xSemaphoreGive(lock);
}

// The decoder, then the picture: 160 x 120 where the block has room, else 120 x 90
static bool begin(void)
{
#if RADIO_AIR_MEM
	size_t len = 0;
	uint8_t *m = radio_air_idle_mem(&len);
	size_t head = (sizeof(sstv_t) + 7u) & ~(size_t)7u;
	uint16_t w = 160, h = 120;

	if (m == NULL || ((uintptr_t)m & 7u) != 0) {
		why = SSTV_WHY_NO_MEM;
		return false;
	}
	if (len < head + (size_t)w * h) {
		w = 120;
		h = 90;
	}
	if (len < head + (size_t)w * h) {
		why = SSTV_WHY_NO_MEM;
		return false;
	}
	if (!fm_rx_audio_start(FM_RX_AUDIO_SSTV)) {
		why = SSTV_WHY_NO_AUDIO;
		return false;
	}
	take();
	dec = (sstv_t *)(void *)m;
	running = sstv_init(dec, fm_rx_audio_rate(), m + head, w, h);
	if (!running)
		dec = NULL;
	give();
	if (!running) {
		fm_rx_audio_stop(FM_RX_AUDIO_SSTV);
		why = SSTV_WHY_NO_AUDIO;	// a rate the decoder can't take
	}
	return running;
#else
	why = SSTV_WHY_NO_MEM;
	return false;
#endif
}

void radio_sstv_release(void)
{
	if (!running)
		return;
	fm_rx_audio_stop(FM_RX_AUDIO_SSTV);
	take();
	running = false;
	dec = NULL;			// the memory is the air modes' again
	give();
}

bool radio_sstv_wanted(void) { return want; }

bool radio_sstv_listening(void) { return running; }

void radio_sstv_service(bool fm_rx)
{
	if (lock == NULL)
		lock = xSemaphoreCreateMutex();
	if (!want || !fm_rx) {
		radio_sstv_release();
		why = fm_rx ? SSTV_WHY_OK : SSTV_WHY_NOT_FM;
		return;
	}
	if (!fm_rx_audio_can()) {
		why = SSTV_WHY_NO_AUDIO;
		return;
	}
	// APRS gives the audio up in the same poll (radio_sm.c), before this
	if (!running && (lock == NULL || fm_rx_audio_user() != 0 || !begin()))
		return;
	why = SSTV_WHY_OK;
	int16_t buf[80];		// 10 ms at 8 kHz
	size_t k;

	while ((k = fm_rx_audio_read(buf, sizeof buf / sizeof buf[0])) != 0) {
		take();
		sstv_feed(dec, buf, k);
		give();
	}
}

void ui_svc_sstv_run(bool on) { want = on; }

bool ui_svc_sstv_view(sstv_view_t *v)
{
	memset(v, 0, sizeof *v);
	v->last_vis = 0xFFu;
	v->mode = "";
	take();
	v->running = running;
	v->why = why;
	if (running && dec != NULL) {
		v->state = dec->state;
		v->last_vis = dec->last_vis;
		v->mode = sstv_mode_name(dec);
		v->lines_done = sstv_lines_done(dec);
		v->lines = sstv_mode_lines(dec);
		v->w = dec->w;
		v->h = dec->h;
		v->hz = sstv_audio_hz(dec);
		v->pictures = dec->pictures;
		v->rows = dec->rows;
	}
	give();
	return v->running;
}

bool ui_svc_sstv_row(uint16_t y, uint8_t *out, uint16_t max)
{
	bool ok = false;

	take();
	if (running && dec != NULL && y < dec->h && max >= dec->w) {
		memcpy(out, dec->img + (size_t)y * dec->w, dec->w);
		ok = true;
	}
	give();
	return ok;
}

void ui_svc_sstv_rearm(void)
{
	take();
	if (running && dec != NULL)
		sstv_rearm(dec);
	give();
}
#endif
