// SPDX-License-Identifier: GPL-3.0-or-later
// TETRA trunked downlink (TMO, EN 300 392-2): bursts, the cell's identity and time, and the clear signalling that says
// which group talks on which timeslot. Receive only. With the cell's key put in (EN 300 392-7: SCK or CCK), encrypted
// signaling is read as clear and the traffic's key stream is given; without it an encrypted PDU gives only its
// encrypted address. Message contents (SDS) are not read.
//
// Ported from portapack-tetra (pyopower), checked there against tetra-kit; the (30,14) Reed-Muller decoder follows
// tetra-kit's (GPL-3.0).
#ifndef TETRA_DL_H
#define TETRA_DL_H

#include <stdbool.h>
#include <stdint.h>
#include "tetra_tea.h"

#define TETRA_NB_PDU	7		// neighbor cells in one D-NWRK-BROADCAST
#define TETRA_NB_MAX	12		// kept: a cell names a few at a time, more over several broadcasts
#define TETRA_AACH_SEEN	8
#define TETRA_KEY_BAD	12u
#define TETRA_HIST_BITS	1024u		// a power of two, more than a burst and the next one's training

// CMCE PDUs (14.7.1) a resource may carry
enum { TETRA_D_CONNECT = 2, TETRA_D_RELEASE = 6, TETRA_D_SETUP = 7, TETRA_D_TX_CEASED = 9, TETRA_D_TX_GRANTED = 11,
       TETRA_PDU_NONE = 0xFF };

// A MAC-RESOURCE (21.4.3.1) with what could be read of its call control PDU
typedef struct {
	uint32_t ssi;			// the address: a group's for a group call; 0 with an event label alone
	uint32_t party;			// who talks (D-SETUP, D-TX-GRANTED), 0 not sent
	uint16_t carrier;		// allocated carrier number, with alloc
	uint16_t call_id;		// with pdu
	uint8_t addr_type;		// 6: ssi comes with usage_marker
	uint8_t usage_marker;		// ties a traffic timeslot (its AACH) to ssi
	uint8_t enc;			// air interface encryption, 0 clear
	bool dec;			// enc, and decrypted with the key: ssi is the true address and the rest was read
	uint8_t timeslots;		// allocated, bit 3 is timeslot 1
	uint8_t pdu;			// TETRA_D_xxx
	uint8_t service;		// D-SETUP: basic service; bit 4 end-to-end encryption
	uint8_t tn;			// timeslot it came on, 0 not known
	bool alloc;
} tetra_res_t;

typedef struct {
	uint16_t carrier, la;		// la 0: not sent
	uint8_t cell_id;
	uint8_t band, offset;		// band 0: the serving cell's
} tetra_nb_t;

typedef void (*tetra_res_fn)(void *ctx, const tetra_res_t *r);
// A traffic timeslot: 432 bits, descrambled, most significant first. stolen: its first half was signaling.
// sure: how sure each bit is (tetra_code.h), or NULL. slot NULL: one of the call's was lost, to be filled in.
// While it runs, slot_ks is the timeslot's key stream when the call is encrypted and the key is there, else NULL
typedef void (*tetra_slot_fn)(void *ctx, uint8_t usage_marker, const uint8_t slot[54], const uint8_t *sure, bool stolen);

typedef struct {
	tetra_res_fn on_res;
	void *res_ctx;
	tetra_slot_fn on_slot;		// NULL at first: set it after tetra_dl_init, with res_ctx for its context
	const tetra_key_t *key;		// NULL at first, as on_slot; kept by tetra_dl_retune
	uint32_t hz;			// the carrier received, for the key: 0 the main one. Cleared by tetra_dl_retune
	const uint8_t *slot_ks;
	// Cell. valid: the BSCH was read; sysinfo: main_hz and la too
	bool valid, sysinfo;
	uint16_t mcc, mnc, la, services;
	uint8_t cc;
	uint8_t band, offset;
	uint32_t main_hz;
	uint8_t nb_n;
	tetra_nb_t nb[TETRA_NB_MAX];	// the last broadcast's in its order, then those of the ones before; a new cell clears it
	uint16_t resel;			// cell reselection parameters (18.5.4), 0 not sent
	uint16_t main_cn;		// main carrier's number, with sysinfo
	bool hyper_ok;			// hn known: SYSINFO sent it
	uint16_t hn;			// hyperframe, counted on from SYSINFO's
	// Time of the burst being received, with time_ok
	bool time_ok;
	uint8_t tn, fn, mn;
	uint8_t slot[4];		// what each timeslot's last AACH said: 2 common control, 0 free, 1 assigned
					// control, 4 and up traffic (its usage marker); 0xFF not seen
	uint32_t um_seen[2];		// bit n: usage marker n was on this carrier's AACH since the reader cleared it
	// Counters
	uint32_t bursts, traffic, crc_good, crc_bad, resources, bsch;
	uint32_t filled;		// timeslots of only_um's call that didn't come
	uint32_t decrypted;		// encrypted PDUs read with the key
	uint8_t key_bad;		// how far what it decrypts is from TM-SDUs
	bool key_wrong;			// it got to TETRA_KEY_BAD: not the cell's key, until it is back to 0

	// Private from here on
	uint64_t sr;
	uint32_t w, since, pending;
	uint8_t pend_type, pend_tn, pend_fn, pend_mn, missed, sb_count;
	uint16_t pend_hn;
	bool synced, have_pend, second_stolen, frag_on;
	bool guess;			// the pending burst's training sequence wasn't seen: read where the cadence puts it
	uint8_t at_en, at_ep;		// errors in the two training sequences where the last one was due
	uint8_t train_err;		// the pending burst's: errors in its training sequence (guessed: where it was due)
	int8_t slip;			// ... bits off the count where it was found (0 on it, guessed or the first)
	uint8_t ks_state;		// the pending timeslot's key stream: 0 not made, 1 ks_len bytes of it made, 2 can't be
	uint8_t ks_len;
	uint16_t ks_base;		// the block's first in it: 216 a second half slot
	uint32_t um_enc[2];		// bit n: usage marker n's call is encrypted on the air
	uint8_t ks[TETRA_KS_BYTES];
	uint8_t hist[TETRA_HIST_BITS / 8];
	uint8_t hist_sure[TETRA_HIST_BITS / 2];	// how sure each of them is, half a byte a bit
	uint8_t sure[432];		// ... of the block being read; free as surv is
	uint32_t aach[TETRA_AACH_SEEN];	// access assignments received without an error
	uint8_t aach_at;
	uint8_t only_um;		// on_slot only for this usage marker, 0: all
	uint8_t talk_um, talk_tn, fills;	// the call on_slot gets, its timeslot, those filled in a row
	bool aach_ok;			// the last access assignment had no error
	uint8_t seq[54];		// the cell's scrambling sequence
	uint8_t bits[36];		// the block decoded
	uint8_t frag[128];		// a fragmented TM-SDU so far
	uint16_t frag_len;
	uint8_t frag_tn;
	tetra_res_t frag_res;
	uint16_t surv[288];		// Viterbi survivors; free while on_slot runs
} tetra_dl_t;

void tetra_dl_init(tetra_dl_t *m, tetra_res_fn fn, void *ctx);
// A new carrier. same_cell: another carrier of this cell, its scrambling code stays
void tetra_dl_retune(tetra_dl_t *m, bool same_cell);
// A D-NWRK-BROADCAST's n neighbors: first, in their order, then those named before and not now (the oldest dropped)
void tetra_dl_neighbors(tetra_dl_t *m, const tetra_nb_t *nb, unsigned n);
// One dibit as tetra_fm_rx gives it. Decodes a block when its burst ends: up to a 288-step Viterbi
void tetra_dl_rx(tetra_dl_t *m, uint8_t dibit);
// A carrier number as a frequency, with the band and offset given (band 0: the serving cell's); 0 not known
uint32_t tetra_dl_hz(const tetra_dl_t *m, uint16_t carrier, uint8_t band, uint8_t offset);

#endif
