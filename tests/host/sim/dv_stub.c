// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR and YSF radio modules as radioCoreDvTest needs them: a stored channel of the kind becomes the mode, the
// engine runs and every transmission is accepted (the radio core's own checks are what is tested)
#include "radio/radio_dstar.h"
#include "radio/radio_ysf.h"
#include "codeplug/codeplug_modes.h"

bool dv_treble = true;	// what dstarVoiceSetTreble was last told

static bool running_ok(void) { return true; }
static bool prepare_ok(void) { return true; }
static void nothing(void) {}
static uint8_t tx_idle(void) { return AIR_TX_IDLE; }

const radio_air_ops_t radio_dstar_air = { running_ok, NULL, prepare_ok, prepare_ok, nothing, nothing, tx_idle, nothing };
// YSF's transmission as the test sets it (AIR_TX_IDLE: none); its clear goes back to idle
uint8_t dv_ysf_tx = AIR_TX_IDLE;
static uint8_t ysf_tx(void) { return dv_ysf_tx; }
static void ysf_tx_clear(void) { dv_ysf_tx = AIR_TX_IDLE; }
const radio_air_ops_t radio_ysf_air = { running_ok, NULL, prepare_ok, prepare_ok, nothing, nothing, ysf_tx, ysf_tx_clear };

void radio_dstar_init(const hal_audio_t *audio) { (void)audio; }
bool radio_dstar_fits(void) { return true; }
bool radio_dstar_take(channel_t *ch)
{
	if (ch->kind != CODEPLUG_KIND_DSTAR)
		return false;
	ch->mode = RADIO_MODE_DSTAR;
	return true;
}
static bool dstar_on;	// between begin and end: the core picks the running engine's operations
bool radio_dstar_begin(const channel_t *ch, uint16_t number) { (void)ch; (void)number; dstar_on = true; return true; }
void radio_dstar_end(void) { dstar_on = false; }
bool radio_dstar_running(void) { return dstar_on; }
bool radio_dstar_no_call(void) { return false; }
void radio_dstar_retuned(void) {}
bool radio_dstar_poll(radio_dstar_view_t *v) { (void)v; return false; }

void radio_ysf_init(void) {}
bool radio_ysf_fits(void) { return true; }
bool radio_ysf_take(channel_t *ch)
{
	if (ch->kind != CODEPLUG_KIND_YSF)
		return false;
	ch->mode = RADIO_MODE_YSF;
	return true;
}
bool radio_ysf_begin(const channel_t *ch, uint16_t number) { (void)ch; (void)number; return true; }
void radio_ysf_end(void) {}
bool radio_ysf_running(void) { return true; }
bool radio_ysf_no_call(void) { return false; }
// WIRES-X: the commands staged and the state the view shows, set by the test as the node's reply would
unsigned dv_wx_stages;
uint8_t dv_wx_state;
bool radio_ysf_poll(radio_ysf_view_t *v)
{
	if (v->wx_state == dv_wx_state)
		return false;
	v->wx_state = dv_wx_state;
	return true;
}
bool radio_ysf_wx_stage(uint8_t command, uint32_t room, uint32_t now_ms)
{
	(void)command;
	(void)room;
	(void)now_ms;
	dv_wx_stages++;
	dv_wx_state = RADIO_WX_WAITING;
	return true;
}
bool radio_ysf_wx_transmitting(void) { return false; }
uint32_t dv_wx_reads;
uint32_t radio_ysf_wx_reads(void) { return dv_wx_reads; }
void radio_ysf_wx_refused(void) { dv_wx_state = RADIO_WX_REFUSED; }
void radio_ysf_wx_tick(uint32_t now_ms) { (void)now_ms; }

// What the rest of the core reaches for when D-STAR and YSF are built (the voice path, WIRES-X, the YSF records)
#include "dstar/dstarVoice.h"
#include "ysf/ysf_codeplug.h"
#include "radio/radio.h"

void dstarVoiceSetMicGainQ8(uint16_t q8) { (void)q8; }
void dstarVoiceSetAgc(bool on) { (void)on; }
void dstarVoiceSetTreble(bool on) { dv_treble = on; }
bool dstarVoiceStreaming(void) { return false; }
void dstarVoiceSetMixer(dstar_voice_mixer_t mixer) { (void)mixer; }
void dstarVoiceSetMicGate(dstar_voice_mic_gate_t gate) { (void)gate; }
bool ysf_conv_save(uint16_t number, const channel_t *ch, const ysf_conv_t *conv) { (void)number; (void)ch; (void)conv; return false; }
bool radio_req_ysf_wx(uint8_t command, uint32_t room, uint32_t rx_hz) { (void)command; (void)room; (void)rx_hz; return false; }
void radio_get_ysf_wx(radio_ysf_wx_view_t *out) { (void)out; }
bool radio_get_ysf_wx_room(uint8_t i, ysf_wx_room_t *out) { (void)i; (void)out; return false; }
