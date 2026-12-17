// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 M17Forge contributors
// M17 voice: engine frames <-> Codec2 3200 <-> PCM blocks (m17Voice.h)
#include "config.h"
#if CONFIG_M17	// the whole file
#include "m17Voice.h"
#include "dsp/miclimit.h"
#include "dsp/micagc.h"

#include <string.h>

#include "codec2.h"
#include "hal_time.h"
#if defined(__arm__) && defined(__thumb2__)
#include "FreeRTOS.h"
#include "task.h"
#define C2_YIELDS	1
#endif

#if (M17_VOICE_QUEUE & (M17_VOICE_QUEUE - 1)) != 0 || (M17_VOICE_TX_QUEUE & (M17_VOICE_TX_QUEUE - 1)) != 0
#error "the M17 voice queues must be powers of two"
#endif
_Static_assert(AUDIO_BLOCK_SAMPLES == 160, "one Codec2 3200 frame per audio block");

#define LOAD(x)		__atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v)	__atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

// ── Codec2's allocator: best fit over the lent regions and the arena, open only while codec2_create runs ──
#define NREGIONS	(M17_VOICE_REGIONS + 1)
static struct {
	uint8_t *base;
	size_t size, used;
} reg[NREGIONS];
static bool arena_open, arena_short;

void *codec2_malloc(size_t n);
void *codec2_calloc(size_t nmemb, size_t n);
void codec2_free(void *p);

// Where codec2_create's allocations go, in its order (3848 640 640 1280 1280 4360 5400 5400 1760 1688 bytes on the
// STM32): the packing that leaves the least in the arena with the stub's 8 KB (0) and the codec's 5856 bytes (1). An
// allocation off the plan, or one its region can't take, goes by best fit
static const uint8_t plan[] = { 0, 0, 0, 0, 1, 1, 2, 2, 0, 2 };
static uint8_t nalloc;

void *codec2_malloc(size_t n)
{
	int best = -1;
	size_t best_left = 0;

	if (!arena_open) {
		arena_short = true;
		return NULL;
	}
	n = (n + 7u) & ~(size_t)7u;
	if (nalloc < sizeof plan) {
		int r = plan[nalloc++];

		if (reg[r].base != NULL && reg[r].size - reg[r].used >= n) {
			reg[r].used += n;
			return reg[r].base + reg[r].used - n;
		}
	}
	for (int i = 0; i < NREGIONS; i++) {
		size_t left = reg[i].size - reg[i].used;

		if (reg[i].base != NULL && left >= n && (best < 0 || left < best_left)) {
			best = i;
			best_left = left;
		}
	}
	if (best < 0) {
		arena_short = true;
		return NULL;
	}
	reg[best].used += n;
	return reg[best].base + reg[best].used - n;
}

void *codec2_calloc(size_t nmemb, size_t n)
{
	void *p;

	if (n != 0 && nmemb > (size_t)-1 / n)
		return NULL;
	p = codec2_malloc(nmemb * n);
	if (p != NULL)
		memset(p, 0, nmemb * n);
	return p;
}

void codec2_free(void *p)
{
	(void)p;	// the regions go as a whole (m17VoiceEnd)
}

// ── Codec2's own stack ──
#define STACK_FILL	0x5AA5A55Au
static uint8_t *stack_top;		// set while M17 runs

#if defined(__arm__) && defined(__thumb2__)
// fn(arg) with sp at top (8-byte aligned); the caller's stack comes back after. Interrupts use the main stack, and a
// context switch in between saves this task's registers here, the stack it runs on until fn returns
__attribute__((naked, noinline)) static void on_stack(void (*fn)(void *), void *arg, void *top)
{
	__asm volatile(
		"push	{r4, lr}\n"
		"mov	r4, sp\n"
		"mov	sp, r2\n"
		"mov	r3, r0\n"
		"mov	r0, r1\n"
		"blx	r3\n"
		"mov	sp, r4\n"
		"pop	{r4, pc}\n");
}
#elif defined(__csky__)
// The same on C-SKY (abiv2: arguments in r0-r3, r4-r11 callee-saved, r14 sp, r15 the link register). Interrupts run on
// a stack of their own (platform/hrc7000/freertos/portasm.S)
void on_stack_csky(void (*fn)(void *), void *arg, void *top);
__asm__(
	"	.text\n"
	"	.align	2\n"
	"	.type	on_stack_csky, @function\n"
	"on_stack_csky:\n"
	"	subi	sp, 8\n"
	"	st.w	r4, (sp, 0)\n"
	"	st.w	r15, (sp, 4)\n"
	"	mov	r4, sp\n"
	"	mov	sp, r2\n"
	"	mov	r3, r0\n"
	"	mov	r0, r1\n"
	"	jsr	r3\n"
	"	mov	sp, r4\n"
	"	ld.w	r15, (sp, 4)\n"
	"	ld.w	r4, (sp, 0)\n"
	"	addi	sp, 8\n"
	"	rts\n"
	"	.size	on_stack_csky, . - on_stack_csky\n");
#define on_stack	on_stack_csky
#else
static void on_stack(void (*fn)(void *), void *arg, void *top)
{
	(void)top;
	fn(arg);
}
#endif

static struct CODEC2 *c2;

typedef struct {
	const uint8_t *in;
	int16_t *pcm;
	uint8_t *out;
} c2_call_t;

static void do_decode(void *arg)
{
	c2_call_t *c = arg;

	codec2_decode(c2, c->pcm, c->in);
}

static void do_encode(void *arg)
{
	c2_call_t *c = arg;

	codec2_encode(c2, c->out, c->pcm);
}

static m17_voice_stats_t stats;

// A Codec2 call takes milliseconds. The audio task shares its priority with the task that runs the air interface's
// soft modem, whose sample ring holds about 20 ms: at one level under, Codec2 runs in the time that task leaves, and the
// audio block is still well within its 20 ms
static uint32_t c2_call(void (*fn)(void *), c2_call_t *c)
{
	uint32_t t0 = hal_micros(), us;
#ifdef C2_YIELDS
	UBaseType_t prio = uxTaskPriorityGet(NULL);

	if (prio > tskIDLE_PRIORITY + 1)
		vTaskPrioritySet(NULL, prio - 1);
#endif
	on_stack(fn, c, stack_top);
#ifdef C2_YIELDS
	if (prio > tskIDLE_PRIORITY + 1)
		vTaskPrioritySet(NULL, prio);
#endif
	us = hal_micros() - t0;
	if (us > stats.c2_us_max)
		stats.c2_us_max = us;
	if (us > 20000u)
		stats.c2_over20++;
	return us;
}

static uint32_t c2_decode(int16_t *pcm, const uint8_t *in)
{
	c2_call_t c = { in, pcm, NULL };

	uint32_t us = c2_call(do_decode, &c);

	stats.c2_dec_calls++;
	stats.c2_dec_us_sum += us;
	if (us > stats.c2_dec_us_max)
		stats.c2_dec_us_max = us;
	return us;
}

static void c2_encode(uint8_t *out, int16_t *pcm)
{
	c2_call_t c = { NULL, pcm, out };

	uint32_t us = c2_call(do_encode, &c);

	stats.c2_enc_calls++;
	stats.c2_enc_us_sum += us;
	if (us > stats.c2_enc_us_max)
		stats.c2_enc_us_max = us;
}

static const hal_audio_t *aud;
static bool streaming;			// radio task only
static m17_voice_mem_t *mem;		// set before the stream starts, cleared after it stops

static uint8_t rx_head, rx_tail;
static uint8_t rx_seq, rx_end_seq;
static uint8_t tx_gen;
static uint8_t tx_head, tx_tail;
static uint16_t mic_gain_q8 = MICLIMIT_UNITY;
static bool agc_on = true;
static micagc_t cb_agc;		// the AGC (micagc.h)
static int16_t cb_pre_prev;	// pre_emphasis's last input sample

static uint8_t cb_tx_gen, cb_seq;
static bool cb_live, cb_primed, cb_playing, cb_speaker, cb_mixing, cb_speaker_unsent;
static uint8_t cb_last[M17_C2_BYTES];	// the last good frame, repeated once for a bad or missing one
static uint8_t cb_repeats;
static bool cb_shed;		// the next good frame is skipped: the last decode ran over (rx_block)
static miclimit_t cb_limit;

// Codec2's assert() (third_party/codec2/rfassert/assert.h): from the audio task, in a decode or an encode
void m17_c2_assert(const char *file, int line)
{
	if (stats.c2_asserts++ == 0) {
		strncpy(stats.c2_assert_file, file, sizeof stats.c2_assert_file - 1);
		stats.c2_assert_line = (uint16_t)line;
	}
}
static m17_voice_mixer_t mixer;
static m17_voice_mic_gate_t mic_gate;

// ── hooks (provider's task) ──
static void rx_start(void *ctx)
{
	(void)ctx;
	STORE(rx_seq, (uint8_t)(rx_seq + 1));
}

static void rx_voice(const uint8_t c[M17_C2_BYTES], bool bad, void *ctx)
{
	uint8_t h = rx_head;
	m17_voice_entry_t *e;

	(void)ctx;
	if (rx_end_seq == rx_seq)
		rx_start(NULL);
	stats.rx_in++;
	if ((uint8_t)(h - LOAD(rx_tail)) >= M17_VOICE_QUEUE) {
		stats.rx_overflows++;
		return;
	}
	e = &mem->q[h & (M17_VOICE_QUEUE - 1)];
	e->seq = rx_seq;
	e->bad = bad;
	memcpy(e->c2, c, M17_C2_BYTES);
	STORE(rx_head, (uint8_t)(h + 1));
}

static void rx_end(void *ctx)
{
	(void)ctx;
	STORE(rx_end_seq, rx_seq);
}

static bool tx_voice(uint8_t c[M17_C2_BYTES], void *ctx)
{
	uint8_t g = LOAD(tx_gen), t = tx_tail, h = LOAD(tx_head);

	(void)ctx;
	while (t != h && mem->tq[t & (M17_VOICE_TX_QUEUE - 1)].gen != g)
		t++;
	if (t == h) {
		STORE(tx_tail, t);
		return false;
	}
	memcpy(c, mem->tq[t & (M17_VOICE_TX_QUEUE - 1)].c2, M17_C2_BYTES);
	STORE(tx_tail, (uint8_t)(t + 1));
	stats.tx_frames++;
	return true;
}

static const m17_engine_hooks_t hooks = { rx_start, rx_voice, rx_end, tx_voice };

// ── audio callback ──
static void speaker(bool on)
{
	if (cb_speaker != on || LOAD(cb_speaker_unsent)) {
		cb_speaker = on;
		STORE(cb_speaker_unsent, false);
		if (aud != NULL && aud->speaker_pcm != NULL)
			aud->speaker_pcm(on);
	}
}

static void silence(int16_t *spk)
{
	memset(spk, 0, AUDIO_BLOCK_SAMPLES * sizeof(int16_t));
}

// A bad or missing frame: the last good one once more, then silence
static void conceal(int16_t *spk)
{
	stats.rx_concealed++;
	if (cb_repeats++ == 0)
		c2_decode(spk, cb_last);
	else
		silence(spk);
}

static void rx_block(int16_t *spk)
{
	uint8_t seq = LOAD(rx_seq), t, h, queued;
	bool ended;

	if (seq != cb_seq) {
		cb_seq = seq;
		cb_live = true;
		cb_primed = cb_playing = cb_speaker = false;
		cb_repeats = 1;		// nothing good yet: silence
		cb_shed = false;
		stats.rx_peak = 0;
	}
	t = rx_tail;
	h = LOAD(rx_head);
	while (t != h && mem->q[t & (M17_VOICE_QUEUE - 1)].seq != cb_seq)
		t++;
	STORE(rx_tail, t);
	ended = LOAD(rx_end_seq) == cb_seq;
	queued = (uint8_t)(h - t);
	if (!cb_live) {
		silence(spk);
		return;
	}
	if (!cb_primed) {
		if (queued < M17_VOICE_PRIME && !(ended && queued > 0)) {
			if (ended)
				cb_live = false;
			silence(spk);
			return;
		}
		cb_primed = cb_playing = true;
		stats.rx_calls++;
		speaker(true);
	}
	if (queued == 0) {
		if (ended) {
			cb_live = cb_playing = false;
			speaker(false);
			silence(spk);
			return;
		}
		stats.rx_underruns++;
		conceal(spk);
		return;
	}
	const m17_voice_entry_t *e = &mem->q[t & (M17_VOICE_QUEUE - 1)];

	if (e->bad) {
		stats.rx_bad++;
		conceal(spk);
	} else if (cb_shed) {
		// The last decode took longer than a block, the soft modem's share included: this one is skipped (a gap
		// in the speech) so the CPU catches up. A busy CPU must not leave the idle task starved until the
		// watchdog restarts the radio
		cb_shed = false;
		memcpy(cb_last, e->c2, M17_C2_BYTES);
		stats.rx_shed++;
		silence(spk);
	} else {
		memcpy(cb_last, e->c2, M17_C2_BYTES);
		cb_repeats = 0;
		cb_shed = c2_decode(spk, cb_last) > M17_VOICE_SHED_US;
		stats.rx_frames++;
		for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
			uint32_t a = (uint32_t)(spk[i] < 0 ? -spk[i] : spk[i]);

			if (a > stats.rx_peak)
				stats.rx_peak = a;
		}
	}
	STORE(rx_tail, (uint8_t)(t + 1));
}

// The microphone's level for Codec2 (m17VoiceSetAgc): Codec2 has no gain of its own, and at the microphone's level
// its post filter takes the weaker harmonics, the upper ones, for background noise and randomizes their phases: the
// speech goes robotic and dull. The AGC lifts it (micagc.h)
// First order pre-emphasis, y = x - a x[n-1] (a = M17_PRE_EMPH_Q15): the microphone's speech is mostly under
// 300 Hz, and Codec2's sinusoidal model then spends itself on the pitch and leaves the upper harmonics, which carry
// the consonants, near its noise floor (a closed, dull voice). +12 dB from 300 Hz to 3 kHz, as FM's pre-emphasis
static void pre_emphasis(const int16_t *in, int16_t *out)
{
	int32_t prev = cb_pre_prev;

	for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
		int32_t x = in[i], y = x - ((prev * (int32_t)M17_PRE_EMPH_Q15) >> 15);

		out[i] = (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
		prev = x;
	}
	cb_pre_prev = (int16_t)prev;
}

static void tx_block(uint8_t g, const int16_t *mic)
{
	int16_t scaled[AUDIO_BLOCK_SAMPLES];
	uint16_t gain = LOAD(mic_gain_q8);
	uint8_t h = tx_head;

	if (mic == NULL) {
		memset(scaled, 0, sizeof scaled);
	} else {
		int16_t pre[AUDIO_BLOCK_SAMPLES];

		pre_emphasis(mic, pre);
		miclimit_block(&cb_limit, micagc_gain(&cb_agc, LOAD(agc_on), pre, AUDIO_BLOCK_SAMPLES, gain), pre, scaled,
			       AUDIO_BLOCK_SAMPLES);
	}
	for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
		uint32_t a = (uint32_t)(scaled[i] < 0 ? -scaled[i] : scaled[i]);

		if (a > stats.tx_mic_peak)
			stats.tx_mic_peak = a;
	}
	stats.tx_encoded++;
	if ((uint8_t)(h - LOAD(tx_tail)) >= M17_VOICE_TX_QUEUE) {
		uint8_t drop[M17_C2_BYTES];

		c2_encode(drop, scaled);	// the encoder keeps its history
		stats.tx_dropped++;
		return;
	}
	m17_voice_tx_entry_t *e = &mem->tq[h & (M17_VOICE_TX_QUEUE - 1)];

	e->gen = g;
	c2_encode(e->c2, scaled);
	STORE(tx_head, (uint8_t)(h + 1));
}

void m17VoiceAudioBlock(const int16_t *mic, int16_t *spk, void *ctx)
{
	uint8_t g;
	m17_voice_mixer_t mix;

	(void)ctx;
	if (LOAD(mem) == NULL) {
		silence(spk);
		return;
	}
	g = LOAD(tx_gen);
	if (g & 1u) {
		if (g != cb_tx_gen) {
			cb_tx_gen = g;
			stats.tx_mic_peak = 0;
			micagc_reset(&cb_agc);
			cb_pre_prev = 0;
			miclimit_reset(&cb_limit, LOAD(mic_gain_q8));
		}
		m17_voice_mic_gate_t gate = LOAD(mic_gate);

		if (gate != NULL && gate()) {
			mic = NULL;
			stats.tx_mic_muted++;
		}
		tx_block(g, mic);
		silence(spk);
	} else {
		cb_tx_gen = g;
		rx_block(spk);
	}
	mix = LOAD(mixer);
	if (mix != NULL && mix(spk)) {
		cb_mixing = true;
		speaker(true);
	} else if (cb_mixing) {
		cb_mixing = false;
		if (!cb_playing)
			speaker(false);
	}
	if (LOAD(cb_speaker_unsent))
		speaker(cb_speaker);
}

// ── radio task ──
static void stream_start(void)
{
	STORE(cb_speaker_unsent, true);
	streaming = aud->start(m17VoiceAudioBlock, NULL);
}

void m17VoiceInit(const hal_audio_t *audio)
{
	aud = audio;
}

static void do_create(void *arg)
{
	*(struct CODEC2 **)arg = codec2_create(CODEC2_MODE_3200);
}

static uint32_t stack_unused(const m17_voice_mem_t *m)
{
	const uint32_t *w = (const uint32_t *)m->stack;
	uint32_t n = 0;

	while (n < M17_VOICE_STACK / 4 && w[n] == STACK_FILL)
		n++;
	return n * 4u;
}

bool m17VoiceBegin(m17_voice_mem_t *m, const m17_voice_region_t *lent)
{
	struct CODEC2 *made = NULL;
	uint32_t *w = (uint32_t *)m->stack;

	rx_head = rx_tail = 0;
	rx_seq = rx_end_seq = 0;
	tx_head = tx_tail = 0;
	tx_gen = cb_tx_gen = 0;
	cb_seq = 0;
	cb_live = cb_primed = cb_playing = cb_speaker = cb_mixing = false;
	for (uint32_t i = 0; i < M17_VOICE_STACK / 4; i++)
		w[i] = STACK_FILL;
	stack_top = (uint8_t *)m->stack + sizeof m->stack;
	memset(reg, 0, sizeof reg);
	for (int i = 0; i < M17_VOICE_REGIONS && lent != NULL; i++) {
		if (lent[i].base != NULL && ((uintptr_t)lent[i].base & 7u) == 0) {
			reg[i].base = lent[i].base;
			reg[i].size = lent[i].size;
		}
	}
	reg[M17_VOICE_REGIONS].base = (uint8_t *)m->arena;
	reg[M17_VOICE_REGIONS].size = sizeof m->arena;
	arena_open = true;
	arena_short = false;
	nalloc = 0;
	on_stack(do_create, &made, stack_top);
	arena_open = false;
	stats.arena_used = (uint32_t)reg[M17_VOICE_REGIONS].used;
	stats.lent_used = 0;
	for (int i = 0; i < M17_VOICE_REGIONS; i++)
		stats.lent_used += (uint32_t)reg[i].used;
	stats.stack_free = stack_unused(m);
	if (made == NULL || arena_short) {
		c2 = NULL;
		stats.begin_fails++;
		return false;
	}
	// The decoder's LPC post filter stays; its bass boost goes: Codec2's own default, it halves the 1-2 kHz band
	// against the speech sent, on top of a radio's small speaker
	codec2_set_lpc_post_filter(made, 1, 0, 0.2f, 0.5f);
	c2 = made;
	STORE(mem, m);
	return true;
}

void m17VoicePoll(void)
{
	if (!streaming && aud != NULL && LOAD(mem) != NULL && LOAD(rx_seq) != 0)
		stream_start();
}

void m17VoiceTx(bool on)
{
	if (LOAD(mem) == NULL || on == ((tx_gen & 1u) != 0))
		return;
	STORE(tx_gen, (uint8_t)(tx_gen + 1));
	if (on && !streaming && aud != NULL)
		stream_start();
}

void m17VoiceSetMicGainQ8(uint16_t q8)
{
	STORE(mic_gain_q8, q8);
}

void m17VoiceSetAgc(bool on)
{
	STORE(agc_on, on);
}

void m17VoiceEnd(void)
{
	if (streaming && aud != NULL) {
		aud->stop();
		if (aud->speaker_pcm != NULL)
			aud->speaker_pcm(false);
	}
	streaming = false;
	STORE(mem, (m17_voice_mem_t *)NULL);
	c2 = NULL;		// its memory was the caller's
}

bool m17VoiceStreaming(void)
{
	return streaming;
}

void m17VoiceSetMixer(m17_voice_mixer_t m)
{
	STORE(mixer, m);
}

void m17VoiceSetMicGate(m17_voice_mic_gate_t g)
{
	STORE(mic_gate, g);
}

const m17_engine_hooks_t *m17VoiceHooks(void)
{
	return &hooks;
}

void m17VoiceGetStats(m17_voice_stats_t *out)
{
	m17_voice_mem_t *m = LOAD(mem);

	if (m != NULL)
		stats.stack_free = stack_unused(m);
	*out = stats;
}

void m17VoiceResetStats(void)
{
	m17_voice_stats_t keep = stats;

	memset(&stats, 0, sizeof(stats));
	stats.arena_used = keep.arena_used;
	stats.lent_used = keep.lent_used;
	stats.stack_free = keep.stack_free;
	stats.c2_asserts = keep.c2_asserts;
	stats.c2_assert_line = keep.c2_assert_line;
	memcpy(stats.c2_assert_file, keep.c2_assert_file, sizeof stats.c2_assert_file);
}

#endif	// CONFIG_M17
