// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 M17Forge contributors
// M17 voice between the engine (m17_engine.h, Codec2 3200 frames) and the board's PCM audio (hal_audio_t), laid out
// as p25Voice.h: one Codec2 instance (third_party/codec2) in the caller's memory, the decoder and the encoder run
// only in the audio block callback, queues single producer / single consumer, no RTOS call.
//
//  RX: the engine's rx_voice hook queues each frame (two per 40 ms stream frame); the callback decodes one per block.
//      Playback starts once M17_VOICE_PRIME frames are queued. A bad frame, or a block with none queued during a
//      call, repeats the last good frame once, then plays silence.
//  TX: while a transmission is on (m17VoiceTx), each mic block is encoded and queued; the tx_voice hook takes them.
#ifndef RFOUNDRY_M17_VOICE_H
#define RFOUNDRY_M17_VOICE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hal_audio.h"
#include "m17_engine.h"

#define M17_VOICE_QUEUE		16	// received frames (320 ms), power of two
#define M17_VOICE_PRIME		4	// queued before playback starts (two stream frames)
#define M17_PRE_EMPH_Q15	24576	// 0.75 (pre_emphasis)
#define M17_VOICE_SHED_US	25000u	// a decode longer than this (wall time) skips the next frame (rx_block)
#define M17_VOICE_TX_QUEUE	8	// encoded frames waiting for the engine (160 ms), power of two
// Codec2 3200's memory. Its state (26292 bytes on the STM32, best fit, third_party/codec2/README.RadioFoundry) goes
// into the regions the platform lends while M17 runs (m17VoiceBegin's extra) and the rest into M17_VOICE_ARENA. Its
// calls run on their own stack, more than any task has: M17_VOICE_STACK, here too. Decoding reaches 14.7 KB and
// encoding 14.4 KB, measured with a fill (the call graph misses kiss_fft's recursion)
#ifndef M17_VOICE_ARENA		// a platform that lends less sets more (platform.mk)
#define M17_VOICE_ARENA		12544
#endif
#ifndef M17_VOICE_STACK		// a platform whose Codec2 needs less sets less (platform.mk)
#define M17_VOICE_STACK		16384
#endif
#define M17_VOICE_REGIONS	2	// lent regions m17VoiceBegin takes

typedef struct {
	uint8_t seq;		// the call it belongs to
	uint8_t bad;
	uint8_t c2[M17_C2_BYTES];
} m17_voice_entry_t;

typedef struct {
	uint8_t gen;		// the transmission it belongs to
	uint8_t c2[M17_C2_BYTES];
} m17_voice_tx_entry_t;

typedef struct {
	uint64_t stack[M17_VOICE_STACK / 8];	// Codec2's calls run here (lowest address: the stack's end)
	uint64_t arena[M17_VOICE_ARENA / 8];	// Codec2's allocations that the lent regions don't take
	m17_voice_entry_t q[M17_VOICE_QUEUE];
	m17_voice_tx_entry_t tq[M17_VOICE_TX_QUEUE];
} m17_voice_mem_t;

typedef struct {
	uint32_t rx_in, rx_frames, rx_bad, rx_concealed, rx_calls, rx_underruns, rx_overflows, rx_peak;
	uint32_t tx_frames, tx_encoded, tx_dropped, tx_mic_peak, tx_mic_muted;
	uint32_t arena_used;	// bytes Codec2 took of M17_VOICE_ARENA
	uint32_t lent_used;	// ... and of the lent regions
	uint32_t stack_free;	// the least of M17_VOICE_STACK left unused so far
	uint32_t begin_fails;	// Codec2 did not fit
	uint32_t c2_us_max;	// the longest Codec2 call, wall time (other tasks' share included)
	uint32_t c2_enc_us_max, c2_dec_us_max;	// the same, encodes and decodes apart
	uint32_t c2_enc_calls, c2_enc_us_sum;	// encodes and their summed wall time (the mean)
	uint32_t c2_dec_calls, c2_dec_us_sum;
	uint32_t c2_over20;	// calls over 20 ms, one audio block's time
	uint32_t rx_shed;	// good frames not decoded: the decode before ran over M17_VOICE_SHED_US
	uint32_t c2_asserts;	// Codec2's own checks that failed (rfassert/assert.h), and the first one's place
	uint16_t c2_assert_line;
	char c2_assert_file[14];
} m17_voice_stats_t;

void m17VoiceInit(const hal_audio_t *audio);
// A span of memory lent while M17 runs (8-byte aligned), NULL / 0: none
typedef struct {
	void *base;
	size_t size;
} m17_voice_region_t;
// Radio task. lent: M17_VOICE_REGIONS spans Codec2 may also use. False: Codec2 does not fit (nothing runs)
bool m17VoiceBegin(m17_voice_mem_t *mem, const m17_voice_region_t *lent);
void m17VoicePoll(void);
void m17VoiceTx(bool on);
void m17VoiceSetMicGainQ8(uint16_t q8);
// Settings > Mic AGC for M17 too: on, the gain follows the speech (micagc.h); off, a fixed makeup gain
void m17VoiceSetAgc(bool on);
void m17VoiceEnd(void);
bool m17VoiceStreaming(void);
typedef bool (*m17_voice_mixer_t)(int16_t *spk);
void m17VoiceSetMixer(m17_voice_mixer_t mixer);
typedef bool (*m17_voice_mic_gate_t)(void);
void m17VoiceSetMicGate(m17_voice_mic_gate_t gate);
const m17_engine_hooks_t *m17VoiceHooks(void);
void m17VoiceGetStats(m17_voice_stats_t *out);
void m17VoiceResetStats(void);
void m17VoiceAudioBlock(const int16_t *mic, int16_t *spk, void *ctx);

#endif
