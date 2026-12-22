// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The memory the air modes take turns in, one running at a time (radio_nxdn.c, radio_m17.c, radio_dstar.c,
// radio_ysf.c). With P25 built it is P25's while P25 doesn't run (radio_p25_idle_mem, made large enough for each).
// Without P25 it is one block as large as the largest of them (radio_air_mem.c): each mode in memory of its own would
// take their sum.
#ifndef RADIO_AIR_MEM_H
#define RADIO_AIR_MEM_H

#include <stddef.h>
#include "config.h"

// The least the block holds for a tool that borrows it while no air mode runs: Tools > SSTV keeps its decoder and a
// 120 x 90 picture there (radio_sstv.c). Where the modes built need less, the block grows to this
#if CONFIG_SSTV
#define RADIO_AIR_TOOL_BYTES	16384u
#else
#define RADIO_AIR_TOOL_BYTES	0u
#endif

#if CONFIG_P25
#include "radio/radio_p25.h"
// Where P25 runs in a lending vocoder's memory with none of M17, D-STAR and YSF built, P25 keeps no block for the
// others and there is none to name (radio_p25.h): NXDN then has memory of its own
#if !defined(HAL_VOCODER_LEND_BYTES) || CONFIG_M17 || CONFIG_DSTAR || CONFIG_YSF
#define RADIO_AIR_MEM	1
static inline void *radio_air_idle_mem(size_t *len)
{
	return radio_p25_idle_mem(len);
}
#endif
#elif CONFIG_NXDN || CONFIG_M17 || CONFIG_DSTAR || CONFIG_YSF
#define RADIO_AIR_MEM	1
// The block and its size; never NULL (nothing else runs in it)
void *radio_air_idle_mem(size_t *len);
#endif
// 1 when the build has the block: a tool that borrows it (the panorama, SSTV) checks this first
#ifndef RADIO_AIR_MEM
#define RADIO_AIR_MEM	0
#endif

#endif
