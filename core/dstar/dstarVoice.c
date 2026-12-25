// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 M17Forge contributors
// D-STAR voice: engine frames <-> 2400 bit/s MBE codec <-> PCM blocks (dstarVoice.h), laid out as dstarVoice.c
#include "config.h"
#if CONFIG_DSTAR	// the whole file
#include "dstarVoice.h"
#include "dsp/miclimit.h"
#include "dsp/micagc.h"
#include "dsp/rx_agc.h"

#include <stddef.h>
#include <string.h>

#if (DSTAR_VOICE_QUEUE & (DSTAR_VOICE_QUEUE - 1)) != 0 || DSTAR_VOICE_QUEUE > 128
#error "DSTAR_VOICE_QUEUE must be a power of two up to 128"
#endif
#if (DSTAR_VOICE_TX_QUEUE & (DSTAR_VOICE_TX_QUEUE - 1)) != 0 || DSTAR_VOICE_TX_QUEUE > 128
#error "DSTAR_VOICE_TX_QUEUE must be a power of two up to 128"
#endif

#define LOAD(x)		__atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v)	__atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

static const hal_audio_t *aud;
static bool streaming;			// radio task only
static dstar_voice_mem_t *mem;		// set before the stream starts, cleared after it stops
// The state below lives in mem (dstar_voice_mem_t): only used while it is set
#define dec	(mem->v_dec)
#define enc	(mem->v_enc)
#define cb_limit	(mem->v_limit)
#define stats	(mem->v_stats)
#define rx_src	(mem->v_rx_src)
#define rx_msg	(mem->v_rx_msg)
// The caller and the message of the call heard last (provider's task writes, the radio task reads: a torn read shows
// for one poll at most)

// Queue: producer the provider's task (head), consumer the audio callback (tail)
static uint8_t rx_head, rx_tail;
// Call boundaries, written by the provider's task only: a start bumps the sequence, an end copies it
static uint8_t rx_seq, rx_end_seq;

// Transmit. The radio task counts transmissions (odd while one is on); the queue's producer is the audio callback
// (head), its consumer the provider's task (tail). Frames of an earlier transmission are dropped by their count
static uint8_t tx_gen;
static uint8_t tx_head, tx_tail;
static uint16_t mic_gain_q8 = MICLIMIT_UNITY;	// dstarVoiceSetMicGainQ8: the mic samples times this / 256 before encoding
static bool agc_on = true;		// dstarVoiceSetAgc
static bool treble_on = true;		// dstarVoiceSetTreble
static int16_t cb_treble_prev;		// treble's last input sample
static micagc_t cb_agc;			// the mic AGC (micagc.h)

// Audio callback state
static uint8_t cb_tx_gen;		// the transmission the encoder runs for (even: none)
static uint8_t cb_seq;
static bool cb_live, cb_primed, cb_playing, cb_speaker, cb_mixing;
// The stream just (re)started: the speaker route is what its last user left, which may be a beep's own stream that
// had it on. The first block sends cb_speaker whatever it was, or the route (and the board's amplifier) stays on
static bool cb_speaker_unsent;
static uint8_t cb_lead;			// silent blocks left before the first frame plays
static uint32_t cb_call_frames;

static dstar_voice_mixer_t mixer;
static dstar_voice_mic_gate_t mic_gate;

// --- hooks (provider's task) ---

// A call starts: its header (NULL: joined late, no header yet)
static void rx_start(const dstar_header_t *hd, void *ctx)
{
	(void)ctx;
	if (hd != NULL)
		memcpy(rx_src, hd->my, sizeof rx_src);
	else
		memset(rx_src, ' ', sizeof rx_src);
	STORE(rx_seq, (uint8_t)(rx_seq + 1));
}

static void rx_late_header(const dstar_header_t *hd, void *ctx)
{
	(void)ctx;
	memcpy(rx_src, hd->my, sizeof rx_src);
}

static void rx_message(const char text[DSTAR_MESSAGE_CHARS + 1], void *ctx)
{
	(void)ctx;
	memcpy(rx_msg, text, sizeof rx_msg);
	rx_msg[DSTAR_MESSAGE_CHARS] = 0;
}

static void rx_voice(const uint8_t frame[DSTAR_VOICE_BYTES], void *ctx)
{
	(void)ctx;
	if (rx_end_seq == rx_seq) {
		rx_start(NULL, NULL);	// frames with no call open: a new call
	}
	stats.rx_in++;
	uint8_t h = rx_head, used = (uint8_t)(h - LOAD(rx_tail));
	if (used >= DSTAR_VOICE_QUEUE) {
		stats.rx_overflows++;
		return;
	}
	if (used + 1u > stats.rx_queue_max) {
		stats.rx_queue_max = used + 1u;
	}
	dstar_voice_entry_t *e = &mem->q[h & (DSTAR_VOICE_QUEUE - 1)];
	e->seq = rx_seq;
	memcpy(e->frame, frame, DSTAR_VOICE_BYTES);
	STORE(rx_head, (uint8_t)(h + 1));
}

static void rx_end(void *ctx)
{
	(void)ctx;
	STORE(rx_end_seq, rx_seq);
}

// The encoder's next frame (false: none ready; the engine sends silence)
static bool tx_voice(uint8_t frame[DSTAR_VOICE_BYTES], void *ctx)
{
	(void)ctx;
	uint8_t g = LOAD(tx_gen), t = tx_tail, h = LOAD(tx_head);

	while (t != h && mem->tq[t & (DSTAR_VOICE_TX_QUEUE - 1)].gen != g) {
		t++;	// left over from an earlier transmission
	}
	if (t == h) {
		STORE(tx_tail, t);
		return false;
	}
	memcpy(frame, mem->tq[t & (DSTAR_VOICE_TX_QUEUE - 1)].frame, DSTAR_VOICE_BYTES);
	STORE(tx_tail, (uint8_t)(t + 1));
	stats.tx_frames++;
	return true;
}

static const dstar_engine_hooks_t hooks = {
	.rx = { .start = rx_start, .voice = rx_voice, .end = rx_end, .message = rx_message,
		.late_header = rx_late_header },
	.tx_voice = tx_voice,
};

// --- audio callback (audio task) ---

static void speaker(bool on)
{
	if (cb_speaker != on || LOAD(cb_speaker_unsent)) {
		cb_speaker = on;
		STORE(cb_speaker_unsent, false);
		if (aud != NULL && aud->speaker_pcm != NULL) {
			aud->speaker_pcm(on);
		}
	}
}

static void silence(int16_t *spk)
{
	memset(spk, 0, AUDIO_BLOCK_SAMPLES * sizeof(int16_t));
}

static void rx_block(int16_t *spk)
{
	uint8_t seq = LOAD(rx_seq);
	if (seq != cb_seq) {
		// A new call: the decoder starts over. The speaker route may be off (an end, a stop): sent again in any case
		cb_seq = seq;
		cb_live = true;
		cb_primed = cb_playing = cb_speaker = false;
		cb_lead = 0;
		cb_call_frames = 0;
		stats.rx_peak = 0;
		mbe2400_dec_init(&dec);
		rx_level_start(RX_AGC_DSTAR, 0);
	}
	// Drop entries of earlier calls
	uint8_t t = rx_tail, h = LOAD(rx_head);
	while (t != h && mem->q[t & (DSTAR_VOICE_QUEUE - 1)].seq != cb_seq) {
		t++;
	}
	STORE(rx_tail, t);

	bool ended = LOAD(rx_end_seq) == cb_seq;
	uint8_t queued = (uint8_t)(h - t);
	if (!cb_live) {
		silence(spk);
		return;
	}
	if (!cb_primed) {
		if (queued < DSTAR_VOICE_PRIME && !(ended && queued > 0)) {
			if (ended) {
				cb_live = false;	// a call that ended before playing anything
			}
			silence(spk);
			return;
		}
		cb_primed = cb_playing = true;
		cb_lead = DSTAR_VOICE_LEAD;
		stats.rx_calls++;
		speaker(true);
	}
	if (cb_lead != 0) {
		cb_lead--;
		silence(spk);
		return;
	}
	if (queued == 0) {
		if (ended) {
			cb_live = cb_playing = false;
			speaker(false);
			silence(spk);
			return;
		}
		// Nothing in time: the decoder's bad-frame path (repeat the last good frame, then mute)
		stats.rx_underruns++;
		stats.rx_underrun_at = cb_call_frames;
		stats.rx_concealed++;
		mbe2400_dec_frame(&dec, NULL, NULL, spk);
		rx_level(spk, false);
		return;
	}
	const dstar_voice_entry_t *e = &mem->q[t & (DSTAR_VOICE_QUEUE - 1)];
	int run = mbe2400_dec_frame(&dec, e->frame, NULL, spk);
	STORE(rx_tail, (uint8_t)(t + 1));
	if (run != 0) {
		stats.rx_concealed++;
		rx_level(spk, false);
		return;
	}
	stats.rx_frames++;
	cb_call_frames++;
	for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
		uint32_t a = (uint32_t)(spk[i] < 0 ? -spk[i] : spk[i]);
		if (a > stats.rx_peak) {
			stats.rx_peak = a;
		}
	}
	rx_level(spk, true);
}

// The Treble TX tone (dstarVoiceSetTreble), y = x - x[n-1] / 2: -6 dB at DC, +3.5 dB at 4 kHz, about +5.5 dB from
// 1 kHz to 3 kHz against the lows. A handheld held close to the mouth reaches the encoder heavy under 300 Hz and
// 7 dB short over 2 kHz against a gateway's announcements, and the MBE model spends itself on the pitch: muffled. On
// air through a hotspot, close up, it brought 2-3.5 kHz from -17 to -9 dB of the speech (the announcements: -10 to
// -13); a palm's width away it is bright (-3), so it can be turned off (dstar.md 4.1). The idea is Jeff Gustafson's
// D-STAR treble tone (github.com/jeffgus)
static void treble(const int16_t *in, int16_t *out)
{
	int32_t prev = cb_treble_prev;

	for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
		int32_t x = in[i], y = x - (prev >> 1);

		out[i] = (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
		prev = x;
	}
	cb_treble_prev = (int16_t)prev;
}

// One mic block into the transmission g: encoded and queued for the engine. mic NULL: a silent block (the mic gate)
static void tx_block(uint8_t g, const int16_t *mic)
{
	int16_t scaled[AUDIO_BLOCK_SAMPLES];
	uint16_t gain = LOAD(mic_gain_q8);
	uint32_t peak = 0;

	// The mic AGC (micagc.h, as M17's) and the limiter: the microphone reaches here about 30 dB under what the
	// encoder models as speech, which it otherwise codes as background (a silent call); a gain that lifts a quiet
	// mic must not clip a loud one
	if (mic == NULL) {
		memset(scaled, 0, sizeof scaled);	// the mic gate: silence, and the limiter holds its state
	} else {
		int16_t pre[AUDIO_BLOCK_SAMPLES];
		const int16_t *in = mic;

		if (LOAD(treble_on)) {
			treble(mic, pre);
			in = pre;
		}
		miclimit_block(&cb_limit, micagc_gain(&cb_agc, LOAD(agc_on), in, AUDIO_BLOCK_SAMPLES, gain), in, scaled,
			       AUDIO_BLOCK_SAMPLES);
		stats.tx_mic_low_q8 = cb_limit.low_q8;
	}
	for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
		int32_t v = scaled[i];
		if ((uint32_t)(v < 0 ? -v : v) > peak) {
			peak = (uint32_t)(v < 0 ? -v : v);
		}
	}
	if (peak > stats.tx_mic_peak) {
		stats.tx_mic_peak = peak;
	}
	uint8_t h = tx_head;
	if ((uint8_t)(h - LOAD(tx_tail)) >= DSTAR_VOICE_TX_QUEUE) {
		// The engine is not taking frames (not started yet, or ending): the encoder still runs, to keep its history
		uint8_t drop[DSTAR_VOICE_BYTES];

		mbe2400_enc_frame(&enc, scaled, drop);
		stats.tx_encoded++;
		stats.tx_dropped++;
		return;
	}
	dstar_voice_tx_entry_t *e = &mem->tq[h & (DSTAR_VOICE_TX_QUEUE - 1)];
	e->gen = g;
	mbe2400_enc_frame(&enc, scaled, e->frame);
	stats.tx_encoded++;
	if (memcmp(e->frame, mbe2400_silence, DSTAR_VOICE_BYTES) == 0) {
		stats.tx_silent++;
	}
	STORE(tx_head, (uint8_t)(h + 1));
}

void dstarVoiceAudioBlock(const int16_t *mic, int16_t *spk, void *ctx)
{
	(void)ctx;
	if (LOAD(mem) == NULL) {
		silence(spk);
		return;
	}
	uint8_t g = LOAD(tx_gen);
	if ((g & 1u) != 0) {
		if (g != cb_tx_gen) {
			cb_tx_gen = g;
			stats.tx_mic_peak = 0;
			stats.tx_mic_muted = 0;
			miclimit_reset(&cb_limit, LOAD(mic_gain_q8));
			micagc_reset(&cb_agc);
			cb_treble_prev = 0;
			stats.tx_mic_low_q8 = cb_limit.low_q8;
			mbe2400_enc_init(&enc);
		}
		dstar_voice_mic_gate_t gate = LOAD(mic_gate);
		if (gate != NULL && gate()) {
			mic = NULL;	// a beep on the speaker is in the mic too: silence (tx_block)
			stats.tx_mic_muted++;
		}
		tx_block(g, mic);
		silence(spk);
	} else {
		if ((cb_tx_gen & 1u) != 0) {
			// The encoder used the decoder's prediction state: a call still coming in starts from none
			cb_tx_gen = g;
			mbe2400_dec_init(&dec);
		}
		rx_block(spk);
	}
	dstar_voice_mixer_t mix = LOAD(mixer);
	if (mix != NULL && mix(spk)) {
		cb_mixing = true;
		speaker(true);
	} else if (cb_mixing) {
		cb_mixing = false;
		if (!cb_playing) {
			speaker(false);
		}
	}
	if (LOAD(cb_speaker_unsent)) {
		speaker(cb_speaker);
	}
}

// --- radio task ---

static void stream_start(void)
{
	STORE(cb_speaker_unsent, true);	// before the callback can run
	streaming = aud->start(dstarVoiceAudioBlock, NULL);
}

void dstarVoiceInit(const hal_audio_t *audio)
{
	aud = audio;
}

void dstarVoiceBegin(dstar_voice_mem_t *m)
{
	// The stream is stopped (dstarVoiceEnd) and the engine not started: nothing else touches this state now
	rx_head = rx_tail = 0;
	rx_seq = rx_end_seq = 0;
	tx_head = tx_tail = 0;
	tx_gen = cb_tx_gen = 0;
	cb_seq = 0;
	cb_live = cb_primed = cb_playing = cb_speaker = cb_mixing = false;
	memset(&m->v_stats, 0, sizeof m->v_stats);
	memset(m->v_rx_src, ' ', sizeof m->v_rx_src);
	m->v_rx_msg[0] = 0;
	mem = m;	// the macros above reach it; the stream and the engine are still stopped
	dec.s = &m->st;
	dec.p = &m->pr;
	dec.mbe.s = &m->ms;
	dec.mbe.prev = &m->prev;
	dec.mbe.cur = &m->cur;
	dec.mbe.buf = m->buf;
	mbe2400_dec_init(&dec);
	enc.s = &m->st;
	enc.est = &m->est;
	enc.p = &m->pr;
	enc.buf = m->buf;
	STORE(mem, m);
}

void dstarVoicePoll(void)
{
	if (!streaming && aud != NULL && LOAD(mem) != NULL && LOAD(rx_seq) != 0) {
		stream_start();
	}
}

void dstarVoiceTx(bool on)
{
	if (LOAD(mem) == NULL || on == ((tx_gen & 1u) != 0)) {
		return;
	}
	STORE(tx_gen, (uint8_t)(tx_gen + 1));
	if (on && !streaming && aud != NULL) {
		stream_start();
	}
}

void dstarVoiceSetTreble(bool on)
{
	STORE(treble_on, on);
}

void dstarVoiceSetAgc(bool on)
{
	STORE(agc_on, on);
}

void dstarVoiceSetMicGainQ8(uint16_t q8)
{
	STORE(mic_gain_q8, q8);
}

void dstarVoiceEnd(void)
{
	if (streaming && aud != NULL) {
		aud->stop();
		if (aud->speaker_pcm != NULL) {
			aud->speaker_pcm(false);
		}
	}
	streaming = false;
	STORE(mem, (dstar_voice_mem_t *)NULL);
}

bool dstarVoiceStreaming(void)
{
	return streaming;
}

void dstarVoiceSetMixer(dstar_voice_mixer_t m)
{
	STORE(mixer, m);
}

void dstarVoiceSetMicGate(dstar_voice_mic_gate_t g)
{
	STORE(mic_gate, g);
}

const dstar_engine_hooks_t *dstarVoiceHooks(void)
{
	return &hooks;
}

void dstarVoiceGetStats(dstar_voice_stats_t *out)
{
	if (LOAD(mem) != NULL)
		*out = stats;
	else
		memset(out, 0, sizeof *out);
}

void dstarVoiceResetStats(void)
{
	if (LOAD(mem) != NULL)
		memset(&stats, 0, sizeof(stats));
}

bool dstarVoiceRx(void)
{
	return LOAD(mem) != NULL && LOAD(rx_seq) != LOAD(rx_end_seq);
}

bool dstarVoicePlaying(void)
{
	return LOAD(mem) != NULL && LOAD(cb_playing);
}

void dstarVoiceHeard(char src[9], char msg[DSTAR_MESSAGE_CHARS + 1])
{
	unsigned n = 8;

	if (LOAD(mem) == NULL) {
		src[0] = 0;
		if (msg != NULL)
			msg[0] = 0;
		return;
	}
	for (unsigned i = 0; i < 8; i++)
		src[i] = rx_src[i] >= ' ' && rx_src[i] <= '~' ? (char)rx_src[i] : ' ';
	while (n && src[n - 1] == ' ')
		n--;
	src[n] = 0;
	if (msg != NULL) {
		memcpy(msg, rx_msg, DSTAR_MESSAGE_CHARS + 1);
		msg[DSTAR_MESSAGE_CHARS] = 0;
	}
}

#endif	// CONFIG_DSTAR
