// SPDX-License-Identifier: GPL-3.0-or-later
// TETRA speech channel TCH/S, full rate (EN 300 395-2 clause 5): a traffic timeslot to its two speech frames
#ifndef TETRA_SPEECH_H
#define TETRA_SPEECH_H

#include <stdint.h>
#include <stdbool.h>

#define TETRA_SLOT_BYTES	54		// 432 bits, most significant first
#define TETRA_FRAME_BYTES	18		// 137 bits, B1 the most significant of the first
#define TETRA_SPEECH_SURV	184		// the workspace: survivors, one word a step

// slot: descrambled. sure: how sure each of its bits is, 0 to 7, or NULL (tetra_code.h). stolen: its first half carried signaling, so only the second frame is there. bad[i]: the frame is
// missing or its CRC wrong; its bits mean nothing. Returns the path's cost: how far the coded bits were from the code
// (a bit off costs 1 and how sure it was), low when they came as sent even if the CRC is wrong
uint16_t tetra_speech_decode(const uint8_t slot[TETRA_SLOT_BYTES], bool stolen, const uint8_t *sure, uint16_t surv[TETRA_SPEECH_SURV],
			 uint8_t frame[2][TETRA_FRAME_BYTES], bool bad[2]);
// Where the coded bits of the last timeslot decoded were off its path, for the debug link: in each eighth of the
// timeslot (its bits in the order they came), and how many of them were sure (4 of 7 or more). Class 0 isn't coded
#define TETRA_SPEECH_SEGS	8u
void tetra_speech_errors(const uint8_t slot[TETRA_SLOT_BYTES], const uint8_t *sure, uint8_t seg[TETRA_SPEECH_SEGS],
			 uint8_t *sure_wrong);
// Air interface encryption (EN 300 392-7 table 6.4): the two frames, B1 first, take the timeslot's key stream from its
// start; only the second one is there when stolen, from bit 216 on
void tetra_speech_decrypt(uint8_t frame[2][TETRA_FRAME_BYTES], bool stolen, const uint8_t ks[TETRA_SLOT_BYTES]);

#endif
