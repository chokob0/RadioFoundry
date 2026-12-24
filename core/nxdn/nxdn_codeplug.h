// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// NXDN conventional channels in the codeplug (docs/spec/nxdn-codeplug.md): the codec from the stored bytes to a plain
// struct the radio core sets the NXDN engine up from. Bytes in, values out: no engine here. Built with CONFIG_NXDN
#ifndef RFOUNDRY_NXDN_CODEPLUG_H
#define RFOUNDRY_NXDN_CODEPLUG_H

#include <stdint.h>
#include <stdbool.h>
#include "codeplug/codeplug.h"
#include "crypto/aes256.h"

#define NXDN_CP_RAN_MAX		63u
#define NXDN_CP_TX_RAN_SET	0x80u	// a stored TX RAN holds a value (clear: the default)
#define NXDN_CP_TX_RAN_DEFAULT	1u	// the TX RAN where the RX RAN is "every RAN"
#define NXDN_CP_GROUP_DEFAULT	1u	// the group of a channel with no contact
#define NXDN_CP_ID_ALL		0xFFFFu	// the all-call contact's group (every group, every unit)
#define NXDN_CP_UNIT_MAX	65519u	// the IDs above are special (TS 1-B)

// A conventional channel's parameter block (2)
#define NXDN_CP_CONV_LEN	3u
#define NXDN_CP_4800		0x04u	// byte 0: 4800 bit/s, else 9600
#define NXDN_CP_DPMR		0x08u	// byte 0: dPMR Mode 1 instead of NXDN (M17Forge; docs/spec/dpmr.md 4); 4800 set too
enum { NXDN_SQUELCH_RAN, NXDN_SQUELCH_SELECTIVE };
typedef struct {
	bool rate9600;
	uint8_t rx_ran;		// 0: every RAN
	uint8_t tx_ran;
	uint8_t squelch;	// NXDN_SQUELCH_*
	bool dpmr;		// dPMR on the NXDN 4800 modulation: the RANs and the squelch are not used
} nxdn_conv_t;

// Decode len bytes of a block (a short one, or none, takes the defaults); never fails: a value out of range is read as
// its default
void nxdn_conv_decode(const uint8_t *b, int len, nxdn_conv_t *out);
// The block for c (NXDN_CP_CONV_LEN bytes): a TX RAN equal to its default is stored as "default"
void nxdn_conv_encode(const nxdn_conv_t *c, uint8_t out[NXDN_CP_CONV_LEN]);
// The radio-wide unit ID from the kind's record (len bytes, -1 = none): when unset or out of range the DMR ID where it
// fits, else 1
uint16_t nxdn_unit_id_decode(const uint8_t *b, int len, uint32_t dmr_id);

// What a conventional call is set up from: the channel's block, our unit ID and the talk target
typedef struct {
	nxdn_conv_t conv;
	uint16_t unit_id;
	uint16_t target;	// group or unit
	bool target_unit;	// target is a unit (a private contact)
	uint8_t tx_cipher;	// absent: clear on a system channel
	uint8_t tx_key_id;	// NXDN_KEY_IDS: absent
} nxdn_conv_cfg_t;
// Channel number's set-up from its tag, the radio-wide record and its record ch (read by codeplug_channel); false when
// it isn't a live NXDN channel
bool nxdn_conv_load(uint16_t number, const channel_t *ch, nxdn_conv_cfg_t *out);
#if CONFIG_DPMR
// dPMR (dpmr.h): our air interface ID, the 7-digit dial string of the channel's DMR ID, else the radio's (0: none
// that maps), and the one called: the talk contact's ID the same way, the all call for an all-call contact or none
uint32_t nxdn_dpmr_own_id(const channel_t *ch);
uint32_t nxdn_dpmr_called(const channel_t *ch);
#endif
// Sets *own_id to the valid system unit ID or zero. Returns whether the system permits transmit.
bool nxdn_system_load(uint8_t system, uint16_t *own_id);
#if CONFIG_NXDN_SCRAMBLER
// Read the matching system key. Zero means missing or invalid.
uint16_t nxdn_system_key(uint8_t system, uint8_t cipher, uint8_t id);
#endif
#if CONFIG_NXDN_AES
// Read the system's AES-256 key id. False: missing
bool nxdn_system_aes_key(uint8_t system, uint8_t id, uint8_t key[AES256_KEY_BYTES]);
#endif
#if CONFIG_NXDN_SCRAMBLER || CONFIG_NXDN_AES
// A system's traffic keys in RAM while its channel is received: a call's key is looked up in the air provider's task,
// where a read of the codeplug's flash takes too long and symbols are lost
#define NXDN_KEYS_SCRAMBLE	16u
#define NXDN_KEYS_AES		8u
typedef struct {
	uint8_t scramble_n, aes_n;
	struct { uint8_t id; uint16_t seed; } scramble[NXDN_KEYS_SCRAMBLE];
#if CONFIG_NXDN_AES
	struct { uint8_t id; uint8_t key[AES256_KEY_BYTES]; } aes[NXDN_KEYS_AES];
#endif
} nxdn_keys_t;
// The keys of system (none: no keys); first: the key ID the channel transmits with, there whatever else is. Key IDs
// past the room are left out: a call with one is as one without its key
void nxdn_keys_load(nxdn_keys_t *k, uint8_t system, uint8_t first);
uint16_t nxdn_keys_scramble(const nxdn_keys_t *k, uint8_t id);		// 0: not there
#if CONFIG_NXDN_AES
bool nxdn_keys_aes(const nxdn_keys_t *k, uint8_t id, uint8_t key[AES256_KEY_BYTES]);
#endif
#endif
// Write ch at number as an NXDN channel (channel-modes.md 2.4): the base record in its safe stand-in shape,
// then the tag with conv's block, transmit allowed unless ch->rx_only. A channel that is NXDN already keeps its tag's
// system, fallback, other flags and what its block holds after conv's (codeplug_tag_rewrite), and under a base-own
// tag its record's own mode; else the tag is new.
// Where an NXDN channel is made from the radio's own settings (the VFO, a mode changed for now) or its block edited
bool nxdn_conv_save(uint16_t number, const channel_t *ch, const nxdn_conv_t *conv);

#endif
