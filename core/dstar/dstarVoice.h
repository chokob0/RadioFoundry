// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 M17Forge contributors
/*
 * D-STAR voice between the engine (dv_engine.h, 72-bit voice frames every 20 ms) and the board's PCM audio
 * (hal_audio_t), laid out as p25Voice.h. The codec is the 2400 bit/s MBE codec (core/mbe/mbe2400.h), whose 72-bit
 * frame with FEC is D-STAR's voice frame as it goes on air.
 *
 *  RX: the engine's voice hook queues each frame; the audio block callback takes one per 20 ms and decodes it.
 *      Playback starts once DSTAR_VOICE_PRIME frames are queued. A block with nothing queued during a call goes to
 *      the decoder as a missing frame: it repeats the last good one, then mutes.
 *  TX: while a transmission is on (dstarVoiceTx) the callback encodes each mic block and queues the frame; the
 *      engine's tx_voice hook takes them. With none ready the engine sends a silence frame.
 *
 * Threading as p25Voice.h. Memory is the caller's (dstar_voice_mem_t), lent by something idle while D-STAR runs.
 */
#ifndef RFOUNDRY_DSTAR_VOICE_H
#define RFOUNDRY_DSTAR_VOICE_H

#include <stdbool.h>
#include <stdint.h>
#include "hal_audio.h"
#include "mbe/mbe2400.h"
#include "mbe/mbe_est.h"
#include "dsp/miclimit.h"
#include "dv_engine.h"

#define DSTAR_VOICE_QUEUE	16	// frames (320 ms), power of two
#define DSTAR_VOICE_PRIME	3	// frames queued before playback starts: the cushion for the modem's jitter
#define DSTAR_VOICE_LEAD	0	// blocks of silence after that
#define DSTAR_VOICE_TX_QUEUE	16	// encoded frames waiting for the engine (320 ms: the header and the preamble)

typedef struct {
	uint8_t seq;		// the call it belongs to
	uint8_t frame[DSTAR_VOICE_BYTES];
} dstar_voice_entry_t;

typedef struct {
	uint8_t gen;		// the transmission it belongs to
	uint8_t frame[DSTAR_VOICE_BYTES];
} dstar_voice_tx_entry_t;

typedef struct {
	uint32_t rx_in, rx_frames, rx_concealed, rx_calls, rx_underruns, rx_underrun_at, rx_overflows, rx_queue_max;
	uint32_t rx_peak;
	uint32_t tx_frames, tx_encoded, tx_dropped, tx_silent, tx_mic_peak, tx_mic_muted, tx_mic_low_q8;
} dstar_voice_stats_t;

// The queues, and the decoder's and the encoder's kept and scratch memory. A radio transmits or receives, so the two
// share the prediction state and the scratch; only the estimator's history is the encoder's own
typedef struct {
	dstar_voice_entry_t q[DSTAR_VOICE_QUEUE];
	dstar_voice_tx_entry_t tq[DSTAR_VOICE_TX_QUEUE];
	mbe_est_state_t est;
	mbe2400_state_t st;
	mbe_params_t pr;
	mbe_state_t ms;
	mbe_frame_t prev, cur;
	int32_t buf[MBE_BUF_WORDS];
	// The rest of the voice path's state lives here too, not in static RAM: it matters only while D-STAR runs
	mbe2400_mem_t v_dec;		// the decoder's pointers into this block
	mbe2400_enc_mem_t v_enc;		// the encoder's
	miclimit_t v_limit;		// the mic gain's limiter, for the transmission on
	dstar_voice_stats_t v_stats;
	uint8_t v_rx_src[8];		// the caller heard last (MY)
	char v_rx_msg[DSTAR_MESSAGE_CHARS + 1];	// its slow-data message
} dstar_voice_mem_t;


void dstarVoiceInit(const hal_audio_t *audio);
void dstarVoiceBegin(dstar_voice_mem_t *mem);
void dstarVoicePoll(void);
void dstarVoiceTx(bool on);
void dstarVoiceSetMicGainQ8(uint16_t q8);
// Settings > Mic AGC for D-STAR too: on, the gain follows the speech; off, a fixed makeup gain (micagc.h)
void dstarVoiceSetAgc(bool on);
// Settings > M17 / D-STAR / YSF > D-STAR treble: the Treble TX tone on (the default) or Flat (dstarVoice.c treble)
void dstarVoiceSetTreble(bool on);
void dstarVoiceEnd(void);
bool dstarVoiceStreaming(void);
typedef bool (*dstar_voice_mixer_t)(int16_t *spk);
void dstarVoiceSetMixer(dstar_voice_mixer_t mixer);
typedef bool (*dstar_voice_mic_gate_t)(void);
void dstarVoiceSetMicGate(dstar_voice_mic_gate_t gate);
const dstar_engine_hooks_t *dstarVoiceHooks(void);
// Zeros while D-STAR is not running
void dstarVoiceGetStats(dstar_voice_stats_t *out);
void dstarVoiceResetStats(void);
// The caller (MY, spaces trimmed) and the slow-data message (msg may be NULL) of the call heard last
void dstarVoiceHeard(char src[9], char msg[DSTAR_MESSAGE_CHARS + 1]);
// A call is open (heard, not ended) / its voice plays
bool dstarVoiceRx(void);
bool dstarVoicePlaying(void);
void dstarVoiceAudioBlock(const int16_t *mic, int16_t *spk, void *ctx);

#endif
