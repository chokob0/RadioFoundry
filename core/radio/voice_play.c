// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// DMR vocoder frames of another air mode to the speaker (voice_play.h)
#include "config.h"
#if CONFIG_P25_PHASE2	// the mode that uses it
#include <stddef.h>
#include "board.h"
#include "radio/voice_play.h"
#include "dmr/ambe/ambeVoice.h"

bool voice_play_can(void)
{
	return board.vocoder != NULL && board.vocoder->present != NULL && board.vocoder->present();
}

void voice_play_open(void)
{
	ambeVoiceStart();
}

void voice_play_close(void)
{
	ambeVoiceStop();
}

bool voice_play_begin(void)
{
	const dmr_voice_sink_t *s = ambeVoiceSink();

	s->begin(NULL, s->ctx);
	return true;
}

void voice_play_frame(const uint8_t frame[9])
{
	const dmr_voice_sink_t *s = ambeVoiceSink();

	s->frame(frame, s->ctx);
}

void voice_play_end(void)
{
	const dmr_voice_sink_t *s = ambeVoiceSink();

	s->end(s->ctx);
}

#endif
