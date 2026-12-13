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
| Mode 2 / 3, data, status messages, encryption | not written. The standard leaves security out of its scope (clause 4); vendor encryption is proprietary |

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
both halves are in. Every call plays: dPMR Mode 1 has no RAN, and the channel code is only shown.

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
