// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The RF panorama on the radio (radio_pano.h)
#include "config.h"
#if CONFIG_PANORAMA
#include <string.h>
#include "FreeRTOS.h"
#include "semphr.h"
#include "board.h"
#include "radio/radio_p25.h"
// The air modes' idle memory (radio_air_mem.h), or where the build has none a block of its own (fewer rows): no air
// mode, or P25 alone in the vocoder's memory (radio_p25_idle_mem's condition)
#if CONFIG_P25
#if defined(HAL_VOCODER_LEND_BYTES) && !(CONFIG_M17 || CONFIG_DSTAR || CONFIG_YSF)
#define OWN_MEM		1
#else
#define OWN_MEM		0
#endif
#else
#define OWN_MEM		!(CONFIG_NXDN || CONFIG_M17 || CONFIG_DSTAR || CONFIG_YSF)
#endif
#include "radio/radio_pano.h"
#if !OWN_MEM
#include "radio/radio_air_mem.h"
#endif

#if OWN_MEM
static uint8_t own_mem[PANO_BINS * 24u];
#endif

static SemaphoreHandle_t lock;
static pano_t pano;
static bool running;
static uint8_t span = 2;		// kept from one opening to the next: 12.5 kHz a bin at first
static bool pending;			// the UI asked for another center or span
static uint32_t pending_hz;
static uint8_t pending_span;

static bool in_band(uint32_t hz) { return board_in_band(hz, false); }

bool radio_pano_begin(uint32_t center_hz)
{
	size_t len = 0;
	void *m;

	if (lock == NULL)
		lock = xSemaphoreCreateMutex();
#if OWN_MEM
	m = own_mem;
	len = sizeof own_mem;
#else
	m = radio_air_idle_mem(&len);
#endif
	if (lock == NULL || m == NULL)
		return false;
	xSemaphoreTake(lock, portMAX_DELAY);
	running = pano_init(&pano, m, len < PANO_BINS * PANO_ROWS_MAX ? len : PANO_BINS * PANO_ROWS_MAX);
	if (running)
		pano_set(&pano, center_hz, span);
	pending = false;
	xSemaphoreGive(lock);
	return running;
}

void radio_pano_end(void)
{
	if (lock == NULL)
		return;
	xSemaphoreTake(lock, portMAX_DELAY);
	running = false;
	pano.rows = NULL;			// the memory is the air modes' again
	xSemaphoreGive(lock);
}

bool radio_pano_running(void) { return running; }

uint32_t radio_pano_tick(int16_t rssi_dbm)
{
	uint32_t hz;

	if (!running)
		return 0;
	xSemaphoreTake(lock, portMAX_DELAY);
	if (pending) {
		pending = false;
		span = pending_span < PANO_SPANS ? pending_span : (uint8_t)(PANO_SPANS - 1u);
		pano_set(&pano, pending_hz, span);
	}
	hz = pano_tick(&pano, rssi_dbm, in_band);
	xSemaphoreGive(lock);
	return hz;
}

void ui_svc_pano_run(bool on) { radio_req_pano(on); }

bool ui_svc_pano_view(pano_view_t *v)
{
	memset(v, 0, sizeof *v);
	if (lock == NULL)
		return false;
	xSemaphoreTake(lock, portMAX_DELAY);
	if (running) {
		v->running = true;
		v->center_hz = pending ? pending_hz : pano.center_hz;
		v->span = pending ? pending_span : pano.span;
		v->step_hz = pano_steps[v->span < PANO_SPANS ? v->span : PANO_SPANS - 1u];
		v->seq = pano.seq;
		v->rows = pano.count;
		v->bin = pano.bin;
	}
	xSemaphoreGive(lock);
	return v->running;
}

bool ui_svc_pano_row(uint8_t age, uint8_t out[PANO_BINS])
{
	const uint8_t *r;

	if (lock == NULL)
		return false;
	xSemaphoreTake(lock, portMAX_DELAY);
	r = running ? pano_row(&pano, age) : NULL;
	if (r != NULL)
		memcpy(out, r, PANO_BINS);
	xSemaphoreGive(lock);
	return r != NULL;
}

void ui_svc_pano_set(uint32_t center_hz, uint8_t s)
{
	if (lock == NULL)
		return;
	xSemaphoreTake(lock, portMAX_DELAY);
	pending_hz = center_hz;
	pending_span = s;
	pending = running;
	if (!running)
		span = s < PANO_SPANS ? s : (uint8_t)(PANO_SPANS - 1u);
	xSemaphoreGive(lock);
}
#endif
