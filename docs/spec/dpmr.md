<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 M17Forge contributors -->

# dPMR

dPMR Mode 1 (peer to peer) voice, ETSI TS 102 658 V2.6.1, as a variant of the NXDN engine ([nxdn.md](nxdn.md)): the
same 4FSK at 2400 symbols/s, the same memory, the same voice path (the 72-bit TCH frames are AMBE+2 frames as DMR's).
Switch: `CONFIG_DPMR`, on by default where `CONFIG_NXDN` is. Clause numbers are TS 102 658's.

State:

| Part | State |
|---|---|
| Frame codec: preamble, header (FS1, MI, CC), payload frames (FS2/CC, CCH, 4 TCH), end (FS3) | written, host tested |
| Receive: header, late entry from the CCH, the IDs, the end | written, host tested; through the soft modem down to noise 300 (NXDN 4800: 400) |
| Transmit | written, host tested (loopback through the receiver) |
| Radio core, channel editor, VFO mode, home screen, debug link | written; checked on a radio |
| On air | transmit checked with dsd-fme (CCH, IDs, voice); receive checked from an SDR replay |
| AES-256 voice, in a format of our own (5) | written, host tested; checked on air with one radio and an SDR (5) |
| Mode 2 / 3, data, status messages, other makes' encryption | not written. The standard leaves security out of its scope (clause 4); vendor encryption is proprietary |

## 1. On air

| Item | Value | Clause |
|---|---|---|
| Symbol rate, shaping | 2400 symbols/s, root raised cosine 0,2; outer deviation 1050 Hz | 5 |
| Preamble | 72 bits of 0x5F | 6.1.1 |
| Header | FS1 (24 symbols), MI0 (120 bits), CC (24 bits), MI1 (120 bits): 156 symbols | 6.1.2 |
| Payload frame | FS2 (12 symbols) or CC, CCH (72 bits: Hamming (12,8), interleaved, PN9 scrambled), 4 TCH of 72 bits: 192 symbols | 6.1.3 |
| End | FS3 (12 symbols) + END (36 symbols) | 6.1.4 |

## 2. Receive

The framer's unit is two payload frames (384 symbols), each pair opened by FS2; FS1 opens the header and FS3 the end.
Without a call in progress an FS2 is taken only when the CCH that follows passes its CRC, so a false sync doesn't open a
call. The CCH carries half an ID per frame (frame numbers 0/1 called, 2/3 calling): a late entry shows the IDs once
both halves are in. Every call of standard content plays: dPMR
Mode 1 has no RAN, and the channel code is only shown. A call whose version field says manufacturer specific (`V` = 3,
table 5.111; what other makes' scrambled calls carry) is shown as encrypted and not played, after two CCHs in a row say
so.

## 3. Radio

A stored NXDN channel with the dPMR bit (4) is dPMR; the VFO takes it from the NXDN settings (debug link bit 3,
`rfoundry_debug.py radio nxdn rate=dpmr`). The VFO's mode tile lists dPMR as a mode of its own, after NXDN: it is NXDN
with the settings' dPMR on, and the choice is kept across power cycles in the settings record (`vfo_ts` bit 6,
[settings-store.md](settings-store.md) 3). The screens name the mode dPMR. Our ID is the channel's DMR ID, else the radio's, read as a 7-digit dial
string (annex A); an ID that doesn't map leaves the channel receive-only. PTT calls the talk contact's ID the same way,
or the all call ("*******"). The channel code sent comes from the transmit frequency (clause 6.1.5.1). The home screen
shows "dPMR CC n", what PTT calls, and the call heard as "calling > called" dial strings.

## 4. Codeplug

The NXDN conventional block ([nxdn-codeplug.md](nxdn-codeplug.md)), byte 0 bit 3 (`NXDN_CP_DPMR`) set, with the 4800
bit (2) set too so a firmware without dPMR reads it as NXDN 4800 (the same modulation). The RAN bytes are kept and not
used.

Transmit cipher and key ID (bytes 3 and 4) are read as on an NXDN channel. Only AES-256 (3) sends; with a scrambler key
(1) PTT is refused (firmware up to v26.12.19 sends such a channel in the clear).

## 5. AES-256 voice (`core/nxdn/dpmr_aes.c`)

`CONFIG_DPMR_AES` (needs `CONFIG_DPMR` and `CONFIG_NXDN_AES_TX`). TS 102 658 puts security out of its scope, so there is
no format to follow and **no other make's radio can take part**. Ours is DMR's AES-256 scheme
([dmr-voice.md](dmr-voice.md) 5.1) in the fields the standard gives the manufacturer. The keys are the AES-256 traffic
keys of the channel's NXDN Conventional system.

| Part | Rule |
|---|---|
| Algorithm | 0x25, AES-256 OFB, as DMR's |
| MI | 32 bits, one a superframe; the next superframe's is 32 steps of DMR's LFSR on |
| IV | The superframe's MI and the three that follow it in the sequence |
| Key stream | The first 16 bytes skipped, then 7 bytes for each of the superframe's 16 TCH, their first 49 bits onto the vocoder's; the FEC is computed again. DMR's own, for 16 vocoder frames instead of 18 |
| Header | Communications_Start with `V` = 3 (manufacturer specific), `M` = 1 (voice with slow data), MI_TYPE 7 and MI_DET 0x25: a key header follows. The IDs are in the clear |
| Key header | A second preamble and header (80 ms), message type 15: ID0+1 and ID2+3 carry algorithm (8 bits), key ID (8), MI of the first superframe (32) |
| A header missed | The key header alone starts the call; without it either, late entry |
| Superframe | CCH as a standard one with `V` = 3, `M` = 1. Its slow data (5.5.29.1, two bytes a frame, the last with CONT set): algorithm, key ID, the next superframe's MI, CRC-CCITT of the six bytes (from 0, inverted, XORed with 0x6969) |
| Late entry | A whole superframe's slow data, then plays from the next one. Until then the call shows as encrypted, and a scan waits up to two superframes for it |
| A lost announcement | The next MI comes from the last one: nothing is held. Frames missing altogether: silent until the next announcement. A single CCH that gives another place in the superframe is taken as misread (its CRC is 7 bits): its frame is silent and the place kept |

The MIs are the positions of the one sequence the radio keeps for DMR AES (dmr-voice.md 5.1.1), used as a DMR call uses
them, so a key shared by DMR and dPMR channels never gives the same key stream twice on one radio. Its limits hold. A
call that reaches the end of the saved reservation ends there. PTT is refused, never sent in the clear: `aes_key` (no
such key, or a build without the switch), `aes_wait` (no saved reservation yet).

Checked on air with a radio (433.450 MHz, 50 mW) and a HackRF: its call decoded with the key, all 176 TCH, no CCH lost;
played back to the radio
eight times, heard with the key: seven from the start (172 to 176 TCH), one from 0.6 s in, both headers missed. With the key missing PTT was refused and nothing was on the air. The
format was checked apart from this code: OpenSSL's AES over the voice we decrypted gives the TCH that DSD-FME reads off
the air (160 of 176; the rest are its own reading errors). Not tried between two radios.
