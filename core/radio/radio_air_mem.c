// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The air modes' shared memory in a build without P25 (radio_air_mem.h): with P25, P25's memory is it.
#include "config.h"
#if !CONFIG_P25 && (CONFIG_NXDN || CONFIG_M17 || CONFIG_DSTAR || CONFIG_YSF)
#include <stdbool.h>
#include <string.h>
#include "radio/radio_air_mem.h"
#if CONFIG_NXDN
#include "radio/radio_nxdn_mem.h"
#endif
#if CONFIG_M17
#include "radio/radio_m17.h"
#endif
#if CONFIG_DSTAR
#include "radio/radio_dstar.h"
#endif
#if CONFIG_YSF
#include "radio/radio_ysf.h"
#endif

static union {
#if CONFIG_NXDN
	radio_nxdn_mem_t nxdn;
#endif
#if CONFIG_M17
	radio_m17_mem_t m17;
#endif
#if CONFIG_DSTAR
	radio_dstar_mem_t dstar;
#endif
#if CONFIG_YSF
	radio_ysf_mem_t ysf;
#endif
#if RADIO_AIR_TOOL_BYTES
	uint8_t tool[RADIO_AIR_TOOL_BYTES];	// radio_air_mem.h
#endif
} mem_u __attribute__((aligned(8)))
#if CONFIG_M17 && defined(RFOUNDRY_ABOVE_HEAP_SECTION)
	// M17's Codec2 stack is in it: above the task stacks (platform.mk), as in P25's block
	__attribute__((section(RFOUNDRY_ABOVE_HEAP_SECTION)))
#endif
	;
#if CONFIG_M17 && defined(RFOUNDRY_ABOVE_HEAP_SECTION)
static bool cleared;
#endif

void *radio_air_idle_mem(size_t *len)
{
#if CONFIG_M17 && defined(RFOUNDRY_ABOVE_HEAP_SECTION)
	if (!cleared) {		// its section is not zeroed at start-up
		memset(&mem_u, 0, sizeof mem_u);
		cleared = true;
	}
#endif
	*len = sizeof mem_u;
	return &mem_u;
}
#endif
