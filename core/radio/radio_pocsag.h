// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// POCSAG on a channel, the radio core's side (docs/spec/pocsag.md 5): the engine (pocsag/pocsag_engine.h) on a
// channel of kind POCSAG; the pages for the channel's RIC go to the message inbox, a page staged by the message
// composer goes out as the radio core keys it (radio_air.h). PTT alone sends nothing: it is refused
#ifndef RADIO_POCSAG_H
#define RADIO_POCSAG_H

#include <stdbool.h>
#include <stdint.h>
#include "codeplug/codeplug.h"
#include "radio/radio_air.h"

typedef struct {
	bool rx;		// a page was heard in the last second
	uint32_t pages;		// pages delivered to the inbox since the channel began
	uint32_t last_ric;
	uint16_t sent, refused;	// pages the composer asked for: keyed, or refused (busy, TX not allowed, ...)
} radio_pocsag_view_t;

bool radio_pocsag_fits(void);	// the provider receives POCSAG (1200 bit/s)
// A channel of kind POCSAG: the radio core runs it in RADIO_MODE_POCSAG. False: not one, or no fit here
bool radio_pocsag_take(channel_t *ch);
bool radio_pocsag_running(void);
bool radio_pocsag_begin(const channel_t *ch, uint16_t number);
void radio_pocsag_end(void);
// The radio core's task: pages heard into the inbox, the view. True when the view changed
bool radio_pocsag_poll(radio_pocsag_view_t *v, uint32_t now_ms);
// The page the next transmission sends (radio core's task, before it keys): false when the engine doesn't run or
// can't transmit, or the RIC is out of range
bool radio_pocsag_stage(uint32_t ric, const char *text);
#define POCSAG_PAGE_TEXT_MAX	80u		// pocsag.h's POCSAG_TEXT_MAX, for code that doesn't include it
#define POCSAG_PAGE_RIC_MAX	0x1FFFFFu
// The text of the page request in hand (radio core's task, before the request): staged with its RIC
void radio_pocsag_set_text(const char *text);
const char *radio_pocsag_text(void);
extern const radio_air_ops_t radio_pocsag_air;

#endif
