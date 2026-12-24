// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
#ifndef RFOUNDRY_RADIO_AES_H
#define RFOUNDRY_RADIO_AES_H

#include "codeplug/codeplug.h"
#include "dmr/call/dmr_call.h"
#include "dmr/dmrAes.h"

// Radio-task-only integration for conventional DMR AES (docs/spec/dmr-voice.md 5.1).
void radio_aes_start(uint32_t saved);
uint8_t radio_aes_tx_deny(const channel_t *ch);
bool radio_aes_configure(const channel_t *ch, dmr_call_config_t *cfg);
// What an AES channel does with packet data (docs/spec/dmr-data.md 13): false, out untouched, off AES channels. AES
// has no data form yet, so packets are held back (DMR_DATA_PRIVACY_BLOCK), never sent in the clear; signaling still goes
struct dmrDataPrivacy_s;
bool radio_aes_data_config(const channel_t *ch, struct dmrDataPrivacy_s *out);
// The 64-bit MI an encrypted P25 call starts from (docs/spec/p25-aes.md 4): a position of the radio's one MI sequence,
// used up by it and never given again, encrypted under key with the chip's UID. 0: none (no saved reservation left)
uint64_t radio_aes_p25_mi(const uint8_t key[DMR_AES_KEY_BYTES]);
// The same for an NXDN AES call's first IV seed (docs/spec/nxdn.md 5.1): apart from P25's under the same key
uint64_t radio_aes_nxdn_seed(const uint8_t key[DMR_AES_KEY_BYTES]);
// An over of the MI sequence itself for a dPMR AES call (docs/spec/dpmr.md 5), as a DMR call takes one: the call counts
// its superframes in tx_used. NULL: none (no saved reservation left)
dmrAesSeq_t *radio_aes_dpmr_over(void);
// Whether it would give one now
bool radio_aes_mi_ready(void);
// Call between overs only, including while tuned to another mode.
void radio_aes_poll(const channel_t *ch, uint32_t own_id, uint32_t now_ms);

#endif
