// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// The memory NXDN and dPMR run in (radio_nxdn.c), in turns with the other air modes (radio_air_mem.h)
#ifndef RADIO_NXDN_MEM_H
#define RADIO_NXDN_MEM_H

#include "nxdn/nxdn_engine.h"
#include "nxdn/nxdn_codeplug.h"

typedef struct {
	nxdn_engine_t eng;
#if CONFIG_NXDN_SCRAMBLER || CONFIG_NXDN_AES
	nxdn_keys_t keys;	// the channel's system's, wiped when the engine stops
#endif
} radio_nxdn_mem_t;

#endif
