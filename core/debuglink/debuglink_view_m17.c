// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 M17Forge contributors
// The m17 section: M17 on the channel (core/radio/radio_m17.h): the call heard, the settings, what the board's provider
// gives, the engine's and the voice path's counters. "m17.built=0" without CONFIG_M17
#include "config.h"
#include "debuglink/debuglink.h"
#if CONFIG_M17
#include "radio/radio_m17.h"
#include "m17/m17Voice.h"
#endif
#if CONFIG_DSTAR
#include "dstar/dstarVoice.h"
#endif

void debuglink_view_m17(const radio_view_t *v, dl_text_t *t)
{
#if CONFIG_M17
	const radio_m17_view_t *n = &v->m17;
	radio_m17_settings_t s;
	radio_m17_stats_t c;
	m17_voice_stats_t vs;

	dl_text(t, "m17.built=1\nm17.on=%u\nm17.rx=%u\nm17.played=%u\nm17.late=%u\nm17.no_src=%u\n",
		(n->flags & RADIO_M17_ON) != 0, (n->flags & RADIO_M17_RX) != 0, (n->flags & RADIO_M17_PLAYED) != 0,
		(n->flags & RADIO_M17_LATE) != 0, (n->flags & RADIO_M17_NO_SRC) != 0);
	dl_text(t, "m17.src=%s\nm17.dst=%s\nm17.can=%u\nm17.tx=%u\nm17.deny=%u\nm17.fit=%u\n", n->src, n->dst, n->can,
		n->tx, v->tx_deny, n->fit);
	radio_m17_settings(&s);
	dl_text(t, "m17.set.src=%s\nm17.set.dst=%s\nm17.set.tx_can=%u\nm17.set.rx_can=%u\n", s.src, s.dst, s.tx_can,
		s.rx_can);
	radio_m17_stats(&c);
	dl_text(t, "m17.begins=%u\nm17.begin_fails=%u\nm17.rx_calls=%u\nm17.tx_calls=%u\nm17.tx_filler=%u\n",
		(unsigned)c.begins, (unsigned)c.begin_fails, (unsigned)c.rx_calls, (unsigned)c.tx_calls,
		(unsigned)c.tx_filler);
	dl_text(t, "m17.frames=%u\nm17.lsf_bad=%u\nm17.lich_bad=%u\nm17.fec_bits=%u\nm17.voice=%u\nm17.can_rejects=%u\n",
		(unsigned)c.frames, (unsigned)c.lsf_bad, (unsigned)c.lich_bad, (unsigned)c.fec_bits, (unsigned)c.voice,
		(unsigned)c.can_rejects);
	dl_text(t, "m17.rx_chunks=%u\nm17.tx_underruns=%u\nm17.tx_syms=%u\n", (unsigned)c.rx_chunks,
		(unsigned)c.tx_underruns, (unsigned)c.tx_syms);
	m17VoiceGetStats(&vs);
	dl_text(t, "m17.v.rx_in=%u\nm17.v.rx_frames=%u\nm17.v.rx_bad=%u\nm17.v.rx_concealed=%u\nm17.v.rx_calls=%u\n",
		(unsigned)vs.rx_in, (unsigned)vs.rx_frames, (unsigned)vs.rx_bad, (unsigned)vs.rx_concealed,
		(unsigned)vs.rx_calls);
	dl_text(t, "m17.v.rx_underruns=%u\nm17.v.rx_overflows=%u\nm17.v.rx_peak=%u\n", (unsigned)vs.rx_underruns,
		(unsigned)vs.rx_overflows, (unsigned)vs.rx_peak);
	dl_text(t, "m17.v.tx_frames=%u\nm17.v.tx_encoded=%u\nm17.v.tx_dropped=%u\nm17.v.tx_mic_peak=%u\n",
		(unsigned)vs.tx_frames, (unsigned)vs.tx_encoded, (unsigned)vs.tx_dropped, (unsigned)vs.tx_mic_peak);
	dl_text(t, "m17.v.tx_mic_muted=%u\nm17.v.arena_used=%u\nm17.v.arena=%u\nm17.v.begin_fails=%u\n",
		(unsigned)vs.tx_mic_muted, (unsigned)vs.arena_used, (unsigned)M17_VOICE_ARENA, (unsigned)vs.begin_fails);
	dl_text(t, "m17.v.c2_us_max=%u\n", (unsigned)vs.c2_us_max);
	dl_text(t, "m17.v.c2_enc=%u/%u/%u\nm17.v.c2_dec=%u/%u/%u\nm17.v.c2_over20=%u\n", (unsigned)vs.c2_enc_calls,
		(unsigned)(vs.c2_enc_calls ? vs.c2_enc_us_sum / vs.c2_enc_calls : 0u), (unsigned)vs.c2_enc_us_max,
		(unsigned)vs.c2_dec_calls, (unsigned)(vs.c2_dec_calls ? vs.c2_dec_us_sum / vs.c2_dec_calls : 0u),
		(unsigned)vs.c2_dec_us_max, (unsigned)vs.c2_over20);
	dl_text(t, "m17.v.rx_shed=%u\n", (unsigned)vs.rx_shed);
	dl_text(t, "m17.v.stack_free=%u\nm17.v.c2_asserts=%u\nm17.v.c2_assert=%s:%u\n", (unsigned)vs.stack_free,
		(unsigned)vs.c2_asserts, vs.c2_assert_file, (unsigned)vs.c2_assert_line);
#else
	(void)v;
	dl_text(t, "m17.built=0\n");
#endif
}

void debuglink_m17_reset(void)
{
#if CONFIG_M17
	radio_m17_reset_stats();
	m17VoiceResetStats();
#endif
}

// The dstar section: D-STAR's voice path (dstarVoice.c). tx_mic_peak 0 through a transmission: no mic reached the
// encoder; tx_silent near tx_encoded: the encoder heard silence
void debuglink_view_dstar(dl_text_t *t)
{
#if CONFIG_DSTAR
	dstar_voice_stats_t vs;

	dstarVoiceGetStats(&vs);
	dl_text(t, "dstar.built=1\ndstar.v.rx_in=%u\ndstar.v.rx_frames=%u\ndstar.v.rx_concealed=%u\ndstar.v.rx_calls=%u\n",
		(unsigned)vs.rx_in, (unsigned)vs.rx_frames, (unsigned)vs.rx_concealed, (unsigned)vs.rx_calls);
	dl_text(t, "dstar.v.rx_underruns=%u\ndstar.v.rx_overflows=%u\ndstar.v.rx_peak=%u\n", (unsigned)vs.rx_underruns,
		(unsigned)vs.rx_overflows, (unsigned)vs.rx_peak);
	dl_text(t, "dstar.v.tx_frames=%u\ndstar.v.tx_encoded=%u\ndstar.v.tx_dropped=%u\ndstar.v.tx_silent=%u\n",
		(unsigned)vs.tx_frames, (unsigned)vs.tx_encoded, (unsigned)vs.tx_dropped, (unsigned)vs.tx_silent);
	dl_text(t, "dstar.v.tx_mic_peak=%u\ndstar.v.tx_mic_muted=%u\ndstar.v.tx_mic_low_q8=%u\n", (unsigned)vs.tx_mic_peak,
		(unsigned)vs.tx_mic_muted, (unsigned)vs.tx_mic_low_q8);
#else
	dl_text(t, "dstar.built=0\n");
#endif
}
