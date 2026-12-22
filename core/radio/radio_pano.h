// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The RF panorama on the radio (CONFIG_PANORAMA, docs/spec/panorama.md): Tools > Panorama sweeps the channel receiver
// around its frequency. It holds the modem as the TETRA receiver does (RREQ_PANO): PTT is refused, the channel comes
// back after. Its rows live in the air modes' idle memory (radio_air_mem.h): none of them runs meanwhile.
#ifndef RADIO_PANO_H
#define RADIO_PANO_H

#include <stdbool.h>
#include <stdint.h>
#include "pano/pano.h"

typedef struct {
	bool running;
	uint32_t center_hz, step_hz;
	uint32_t seq;			// rows done: a new one to draw when it changes
	uint8_t span, rows;		// pano_steps index; rows held
	uint8_t bin;			// being measured
} pano_view_t;

// The radio task
bool radio_pano_begin(uint32_t center_hz);
void radio_pano_end(void);
bool radio_pano_running(void);
// Each poll, the level now: the frequency to tune (0: stay)
uint32_t radio_pano_tick(int16_t rssi_dbm);
void radio_req_pano(bool on);		// radio_task.c

// The UI's task (ui_svc.h declares them too)
void ui_svc_pano_run(bool on);		// while its screen is open
bool ui_svc_pano_view(pano_view_t *v);
bool ui_svc_pano_row(uint8_t age, uint8_t out[PANO_BINS]);
void ui_svc_pano_set(uint32_t center_hz, uint8_t span);	// the next sweep's; the history starts again

#endif
