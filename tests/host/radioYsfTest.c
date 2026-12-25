// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// YSF's radio side (core/radio/radio_ysf.c) between a made-up engine and the two voice paths: the half-rate one
// (ambeVoice.h, made up here) and P25's full-rate one, the real core/p25/p25Voice.c with its decoder and encoder. A
// call goes to the path its data type needs, the board's one PCM stream changes hands in the radio task alone, and a
// VW channel sends VW.
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "radio/radio_ysf.h"
#include "radio/radio_callsign.h"
#include "radio/radio_bands.h"
#include "ysf/ysf_codeplug.h"
#include "codeplug/codeplug_modes.h"
#include "dmr/ambe/ambeVoice.h"
#include "p25/p25Voice.h"

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// ── The board: one PCM stream, a provider that fits ──
static audio_block_cb_t stream;
static int clashes;		// a start while another stream runs, or from a hook
static bool in_hook;
static bool aud_start(audio_block_cb_t cb, void *ctx)
{
	(void)ctx;
	clashes += stream != NULL || in_hook;
	stream = cb;
	return true;
}
static void aud_stop(void) { clashes += in_hook; stream = NULL; }
static const hal_audio_t audio = { .start = aud_start, .stop = aud_stop };
static const hal_air_t air;
const board_t board = { .air = &air, .audio = &audio };

// ── The half-rate path, as ambeVoice.c uses the stream ──
static bool ambe_on;
static int ambe_begins, ambe_ends, ambe_frames, ambe_tx;
static void ambe_block(const int16_t *mic, int16_t *spk, void *ctx) { (void)mic; (void)spk; (void)ctx; }
static void ambe_stream(void)
{
	if (!ambe_on)
		ambe_on = aud_start(ambe_block, NULL);
}
void ambeVoiceStart(void) { ambe_stream(); }
void ambeVoiceStop(void)
{
	if (ambe_on)
		aud_stop();
	ambe_on = false;
}
static void s_begin(const dmr_caller_t *c, void *ctx) { (void)c; (void)ctx; ambe_begins++; ambe_stream(); }
static void s_frame(const uint8_t f[9], void *ctx) { (void)f; (void)ctx; ambe_frames++; }
static void s_end(void *ctx) { (void)ctx; ambe_ends++; }
static const dmr_voice_sink_t sink = { .begin = s_begin, .frame = s_frame, .end = s_end };
const dmr_voice_sink_t *ambeVoiceSink(void) { return &sink; }
static void t_begin(void *ctx) { (void)ctx; ambe_tx++; ambe_stream(); }
static bool t_next(uint8_t f[9], void *ctx) { (void)f; (void)ctx; return false; }
static void t_end(void *ctx) { (void)ctx; }
static const dmr_voice_source_t source = { .begin = t_begin, .next = t_next, .end = t_end };
const dmr_voice_source_t *ambeVoiceSource(void) { return &source; }
const uint8_t dmr_ambe_silence[9] = { 1 };

static uint32_t now_ms = 1000;
uint32_t hal_millis(void) { return now_ms; }

// ── The engine: its hooks, called by the tests as the provider's task calls them ──
static ysf_engine_hooks_t hk;
static ysf_engine_cfg_t got;
static air_tx_state_t tx_state;
uint32_t ysf_engine_fit(const hal_air_t *a, bool narrow) { (void)a; (void)narrow; return AIR_FIT_RX | AIR_FIT_TX; }
bool ysf_engine_begin(ysf_engine_t *e, const hal_air_t *a, const ysf_engine_cfg_t *cfg, const ysf_engine_hooks_t *h,
		      void *ctx)
{
	(void)a;
	(void)ctx;
	memset(e, 0, sizeof *e);
	e->cfg = got = *cfg;
	hk = *h;
	tx_state = AIR_TX_IDLE;
	return true;
}
void ysf_engine_end(ysf_engine_t *e) { (void)e; }
void ysf_engine_retuned(ysf_engine_t *e) { (void)e; }
bool ysf_engine_tx_prepare(ysf_engine_t *e) { got = e->cfg; tx_state = AIR_TX_PRIMING; return true; }
bool ysf_engine_tx_prepare_data(ysf_engine_t *e, const uint8_t d[20]) { (void)e; (void)d; return true; }
bool ysf_engine_tx_go(ysf_engine_t *e) { (void)e; tx_state = AIR_TX_ON; return true; }
void ysf_engine_tx_stop(ysf_engine_t *e) { (void)e; tx_state = AIR_TX_DONE; }
void ysf_engine_tx_abort(ysf_engine_t *e) { (void)e; }
air_tx_state_t ysf_engine_tx_state(const ysf_engine_t *e) { (void)e; return tx_state; }
void ysf_engine_tx_clear(ysf_engine_t *e) { (void)e; tx_state = AIR_TX_IDLE; }
static bool view_rx;
void ysf_engine_view(const ysf_engine_t *e, ysf_engine_view_t *out)
{
	(void)e;
	memset(out, 0, sizeof *out);
	out->rx_active = out->rx_played = view_rx;
	out->tx = tx_state;
}
void air_session_tx_preamble(air_session_t *s, uint8_t dibits, uint16_t ms) { (void)s; (void)dibits; (void)ms; }

// ── The codeplug and the shared memory ──
static uint8_t chan_dt;
bool ysf_conv_load(uint16_t number, const channel_t *ch, ysf_conv_cfg_t *out)
{
	(void)number;
	(void)ch;
	memset(out, 0, sizeof *out);
	out->conv.dt = chan_dt;
	strcpy(out->conv.dest, YSF_CP_DEST_ALL);
	return true;
}
void ysf_identity_load(ysf_identity_t *out) { memset(out, 0, sizeof *out); }
void radio_callsign(char out[CODEPLUG_NAME_LEN + 1]) { strcpy(out, "N0CALL"); }
void ysf_callsign_pack(const char *cs, uint8_t out[YSF_CALLSIGN_LEN])
{
	memset(out, ' ', YSF_CALLSIGN_LEN);
	memcpy(out, cs, strlen(cs));
}
void ysf_callsign_unpack(const uint8_t b[YSF_CALLSIGN_LEN], char out[YSF_CALLSIGN_LEN + 1])
{
	memcpy(out, b, YSF_CALLSIGN_LEN);
	out[YSF_CALLSIGN_LEN] = 0;
}
// radio_bands.h's inline ones ask these: no band is special here
bool radio_bcast_band(uint32_t hz) { (void)hz; return false; }
bool radio_am_tx_refused(uint32_t hz) { (void)hz; return false; }
static radio_ysf_mem_t block __attribute__((aligned(8)));
void *radio_p25_idle_mem(size_t *len) { *len = sizeof block; return &block; }

static radio_ysf_view_t view;
static void tick(void) { (void)radio_ysf_poll(&view); }

static void call(uint8_t dt)
{
	ysf_call_t c = { .fich.dt = dt };

	in_hook = view_rx = true;
	hk.rx_start(&c, NULL);
	in_hook = false;
}
static void hang(void) { in_hook = true; hk.rx_end(NULL); in_hook = view_rx = false; }

static void vw_frames(unsigned n)
{
	in_hook = true;
	for (unsigned i = 0; i < n; i++) {
		uint8_t f[FEC_IMBE88_BYTES];

		for (unsigned k = 0; k < sizeof f; k++)
			f[k] = (uint8_t)(0x35 * (k + 1) + 7 * i);
		f[0] = 60;	// voiced
		hk.rx_vw(f, 0, NULL);
	}
	in_hook = false;
}
static void dn_frames(unsigned n)
{
	static const uint8_t f[9];

	in_hook = true;
	while (n--)
		hk.rx_voice(f, NULL);
	in_hook = false;
}

// Blocks of the stream that were not silent, of n
static unsigned heard(unsigned n)
{
	unsigned loud = 0;

	while (n--) {
		int16_t mic[AUDIO_BLOCK_SAMPLES], spk[AUDIO_BLOCK_SAMPLES] = { 0 };
		bool any = false;

		for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
			mic[i] = (int16_t)(i % 40 < 20 ? 4000 : -4000);
		if (stream != NULL)
			stream(mic, spk, NULL);
		for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
			any |= spk[i] != 0;
		loud += any;
	}
	return loud;
}

static void begin(uint8_t dt)
{
	channel_t ch = { .kind = CODEPLUG_KIND_YSF };

	chan_dt = dt;
	ambe_begins = ambe_ends = ambe_frames = ambe_tx = clashes = 0;
	view_rx = false;
	p25VoiceResetStats();
	CHECK(radio_ysf_begin(&ch, 1), "begins");
}

static void testReceive(void)
{
	begin(YSF_DT_VD_MODE2);
	CHECK(got.dt == YSF_DT_VD_MODE2 && stream == ambe_block, "a DN channel waits on the half-rate stream");
	call(YSF_DT_VD_MODE2);
	dn_frames(5);
	CHECK(ambe_begins == 1 && ambe_frames == 5, "a DN call plays at once");
	hang();
	CHECK(ambe_ends == 1, "... and ends");

	// VW on the same channel: the stream changes over at the next tick, before the first voice frame
	call(YSF_DT_VOICE_FR);
	CHECK(stream == ambe_block, "a hook leaves the streams alone");
	tick();
	tick();
	CHECK((view.flags & RADIO_YSF_PLAYED) != 0, "a VW call shows as played");
	vw_frames(2);
	tick();
	CHECK(stream == p25VoiceAudioBlock, "a VW call plays on the full-rate stream");
	vw_frames(10);
	unsigned n = heard(20);
	CHECK(n >= 10, "its voice is heard: %u of 12 blocks", n);
	hang();
	(void)heard(5);
	CHECK(heard(5) == 0 && ambe_begins == 1 && ambe_frames == 5, "it ends silent, nothing went to the other path");

	// Left with frames queued, then DN, then VW: nothing old is played
	call(YSF_DT_VOICE_FR);
	vw_frames(12);
	hang();
	call(YSF_DT_VD_MODE1);
	dn_frames(1);		// before the tick: dropped, not fed to a stopped stream
	CHECK(ambe_begins == 1 && ambe_frames == 5, "no frame before the stream is its own");
	tick();
	CHECK(stream == ambe_block, "back to the half-rate stream");
	dn_frames(5);
	CHECK(ambe_begins == 2 && ambe_frames == 10, "a V/D-1 call plays after VW");
	hang();
	call(YSF_DT_VOICE_FR);
	tick();
	tick();
	CHECK(heard(20) == 0, "the VW call cut off before is not heard");
	hang();

	call(YSF_DT_DATA_FR);
	tick();
	CHECK((view.flags & RADIO_YSF_PLAYED) == 0, "a Data FR call has no voice");
	hang();
	radio_ysf_end();
	CHECK(stream == NULL && clashes == 0, "one stream at a time, started and stopped in the radio task (%d)", clashes);
}

static void testTransmit(void)
{
	uint8_t f[FEC_IMBE88_BYTES];

	begin(YSF_DT_VOICE_FR);
	CHECK(got.dt == YSF_DT_VOICE_FR && got.silence_vw != NULL, "a VW channel sends VW");
	call(YSF_DT_VD_MODE2);	// the last call heard was DN
	tick();
	dn_frames(5);
	hang();
	CHECK(ambe_frames == 5 && stream == ambe_block, "a VW channel plays a DN call");
	CHECK(radio_ysf_air.tx_prepare() && radio_ysf_air.tx_go(), "PTT");
	CHECK(stream == p25VoiceAudioBlock && ambe_tx == 0, "the microphone goes to the full-rate encoder");
	tick();
	CHECK(stream == p25VoiceAudioBlock, "a tick leaves a transmission its path");
	CHECK(!hk.tx_vw(f, NULL), "no frame before the first block");
	(void)heard(3);
	unsigned n = 0;
	while (hk.tx_vw(f, NULL))
		n++;
	CHECK(n == 3, "a frame each block: %u", n);
	radio_ysf_air.tx_stop();
	CHECK(!hk.tx_vw(f, NULL), "none after PTT");
	radio_ysf_air.tx_clear();
	CHECK(got.vw_lead == YSF_LEAD_HEADERS, "the first over has the lead for a hotspot that scans");
	now_ms += 4000;
	CHECK(radio_ysf_air.tx_prepare() && got.vw_lead == 0, "an answer goes out at once: the hotspot holds YSF");
	tick();
	radio_ysf_air.tx_clear();
	now_ms += 6000;
	CHECK(radio_ysf_air.tx_prepare() && got.vw_lead == YSF_LEAD_HEADERS, "after a pause, the lead again");
	radio_ysf_air.tx_clear();
	radio_ysf_end();
	CHECK(stream == NULL && clashes == 0, "one stream at a time (%d)", clashes);

	begin(YSF_DT_DATA_FR);
	CHECK(got.dt == YSF_DT_VD_MODE2, "a Data FR channel sends DN");
	CHECK(radio_ysf_air.tx_prepare() && ambe_tx == 1 && stream == ambe_block, "... through the half-rate encoder");
	radio_ysf_air.tx_clear();
	radio_ysf_end();
}

int main(void)
{
	p25VoiceInit(&audio);
	radio_ysf_init();
	testReceive();
	testTransmit();
	printf("radioYsfTest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
