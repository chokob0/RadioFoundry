// SPDX-License-Identifier: MIT
// The names the YSF hotspot's tests (from BARF) use for a frame's parts, over this tree's YSF library (core/ysf)
#ifndef YSF_SHIM_H
#define YSF_SHIM_H
#include <string.h>
#include "ysf/ysf_frame.h"

#define YSF_FI_COMMS	YSF_FI_COMMUNICATION
#define YSF_FI_TERM	YSF_FI_TERMINATOR
#define YSF_FT_DN	6
#define YSF_DT_VD2	YSF_DT_VD_MODE2
#define YSF_CS_LEN	YSF_CALLSIGN_LEN
#define YSF_CSD_BYTES	20
#define YSF_FRAME_SYMS	YSF_FRAME_DIBITS
typedef ysf_fich ysf_fich_t;

static inline void ysf_frame_begin(uint8_t frame[YSF_FRAME_BYTES])
{
	memcpy(frame, ysf_sync_bytes, YSF_SYNC_BYTES);
}

static inline void ysf_fich_put(uint8_t frame[YSF_FRAME_BYTES], const ysf_fich *f)
{
	ysf_fich_encode(f, frame + YSF_SYNC_BYTES);
}

// A header's two DCHs, in the frame's payload; its FICH stays
static inline void ysf_csd_put(uint8_t frame[YSF_FRAME_BYTES], const uint8_t csd1[20], const uint8_t csd2[20])
{
	uint8_t whole[YSF_FRAME_BYTES];
	ysf_fich f = { .fi = YSF_FI_HEADER, .dt = YSF_DT_VD_MODE2 };

	ysf_frame_build(&f, csd1, csd2, whole);
	memcpy(frame + YSF_SYNC_BYTES + YSF_FICH_BYTES, whole + YSF_SYNC_BYTES + YSF_FICH_BYTES, YSF_PAYLOAD_BYTES);
}
#endif
