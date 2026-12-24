<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# P25 AES-256 voice

Receive (1 to 3) and, on conventional Phase 1 channels, transmit (4). A P25 call encrypted with AES-256 (algorithm ID 0x84) plays when the channel's system holds the key the call
names. This covers conventional and trunked calls, Phase 1 and Phase 2. Nothing here finds a key. Without the key, a
call stays silent, as before ([p25.md](p25.md)). Switch: `CONFIG_P25_AES`, on with `CONFIG_P25`.

| File | Role |
|---|---|
| `core/crypto/aes256.c` | AES-256 encryption (FIPS-197), shared with DMR AES |
| `core/p25/p25_aes.c` | The MI's LFSR, the IV, the key stream of a superframe, where each voice frame takes its bytes |
| `core/p25/p25_call.c` | Phase 1: the MI from the header and the encryption sync, the IMBE frames decrypted |
| `core/p25/p25p2_rx.c` | Phase 2: the MI from MAC_PTT and the ESS, the AMBE+2 frames decrypted |
| `core/radio/radio_p25.c` | The channel's system's keys, loaded when P25 starts and wiped when it stops |

## 1. Key stream

| Step | Rule |
|---|---|
| MI | 64 bits: the first 8 of the 9 octets a header, encryption sync, MAC_PTT or ESS carries |
| IV | 128 bits: the MI, then 64 more bits of the LFSR C(x) = x^64 + x^62 + x^46 + x^38 + x^27 + x^15 + 1 run from it (shift left, new bit at bit 0, each bit out MSB first) |
| Next MI | The IV's second half: the LFSR 64 steps on. A missed encryption sync is worked out from the last MI |
| Stream | AES-256 in OFB mode from the IV. The first 16 octets are skipped |

## 2. Where each frame takes its octets

| Mode | Superframe | Frame |
|---|---|---|
| Phase 1 | An LDU1 and the LDU2 after it, the stream started at the LDU1 | 11 octets (88 IMBE bits, `P25_IMBE_BYTES` order). An LDU1's frames start at octet 27, an LDU2's at 128. Each LDU's last frame starts 2 octets further on |
| Phase 2 | Four 4V bursts and a 2V: the stream started at the first voice frame after a 2V | 7 octets from octet 16 + 7 n (n 0..17), the first 49 bits on the frame's 49 parameter bits. The frame is then encoded again for the vocoder |

| MI of a superframe | Phase 1 | Phase 2 |
|---|---|---|
| The first | The header's | The MAC_PTT's |
| Each later one | The encryption sync of the LDU2 before it | The ESS read at the 2V before it |
| Late entry | From the first LDU2: that LDU2 stays silent, the next LDU1 plays | From the first ESS: the group before it stays silent |

A late entry's frames that come before the receiver learns the algorithm play as clear frames, as they did before (an
LDU1, or the first group of 4V bursts): noise for up to 180 ms (Phase 1) or 320 ms (Phase 2).

## 3. Keys

Keys are traffic keys ([channel-modes.md](channel-modes.md) 5.4) of the system the channel names, with algorithm 0x84,
the call's 16-bit key ID and 32 octets. A conventional channel names a system of type 2 (P25 conventional), which holds
only keys ([p25-codeplug.md](p25-codeplug.md)). A trunked channel uses its trunked system's keys (type 3). The Codeplug
Editor holds them in the system form. It has a Generate button and handles them as secrets, like every traffic key.

| Rule | Value |
|---|---|
| Keys held | 4 key IDs per system at a time (`P25_AES_KEYS`); more are counted in `p25.aes_keys_dropped` |
| Memory | In P25's own block, which other air modes reuse when P25 stops: wiped first |
| Which key | The one whose key ID the call names. A key ID not held, or another algorithm, stays silent |
| Wrong key, same ID | Plays as noise: nothing in the voice tells a wrong key |
| Skipping encrypted calls | A trunked system's "skip encrypted" option still skips grants marked protected. A call found encrypted on the voice channel is not left when its key is held |

The screen shows such a call as a played one marked ENC. The debug link view has `p25.aes_keys`: the keys loaded at
the last start.

## 4. Transmit

`CONFIG_P25_AES_TX`, on with `CONFIG_P25_AES` and `CONFIG_DMR_AES`. A conventional channel whose parameter block names
a key ([p25-codeplug.md](p25-codeplug.md) 2.4) sends every call encrypted with it. Trunked channels and the VFO send in
the clear; Phase 2 has no transmit side.

Ported from RadioFoundry pull requests [2081](https://github.com/RadioFoundry/RadioFoundry/pull/2081) (Trunkmaan) and
[2015](https://github.com/RadioFoundry/RadioFoundry/pull/2015) (dB-SPL): the frame fields, the encrypted low speed data,
the refusals and the channel's block are theirs. The message indicators' source is not (below).

| Part | Rule |
|---|---|
| Header | The call's first MI, ALGID 0x84, the key ID |
| Each LDU2 | The next superframe's MI, ALGID, key ID in the encryption sync |
| Voice | As in 2. Silence that fills an LDU is encrypted too |
| Low speed data | The two octets before an LDU's last frame's: 115 (LDU1), 216 (LDU2) |
| Link control, status symbols | In the clear: talk group and unit IDs are readable |
| Key | Loaded when P25 starts on the channel, apart from the receive keys; wiped when it stops |

| PTT is refused | Reason shown |
|---|---|
| The system has no such key, or the channel names another algorithm or encrypted IDs | `aes_key` |
| No saved MI reservation yet (about 2 s after the first tune) | `aes_wait` |
| A build without `CONFIG_P25_AES_TX` | refused |

A channel set to encrypt is never sent in the clear: the engine checks key and MI again when a call begins.

**First MI of a call.** OFB must never start twice from one MI under one key. Each call uses up one position of the
sequence DMR AES keeps and saves ([dmr-voice.md](dmr-voice.md) 5.1.1), so no position comes back after a restart. The
MI is the first 64 bits of AES-256, under the channel's key, of the chip's UID (its first word XORed with `P25A`) and
that position. Later superframes step the LFSR. Two calls share a key stream only if their stretches of the 2^64 - 1
sequence meet, which is improbable, not impossible. The limits of the DMR sequence hold here too: change the key after a
factory reset or a settings restore made with the radio off.

Checked on a PC: 540 speech frames encrypted by this transmit path and modulated. DSD-FME with the key gives back 516
of them exactly, and 518 of the same speech sent in the clear (the rest differ by 1 to 3 bits); with another key, none.

On air with a radio of ours (full image, 433.450 MHz, 50 mW) and a HackRF: two calls recorded, each with its own first MI.
Ours decodes 207 voice frames of each without bit errors; DSD-FME with the key gives 205 of the same 207 of the first,
with another key none. The recording played back to the radio is heard as an encrypted call with the key. With the key
gone PTT is refused (`aes_key`) and nothing goes out. Not tried against a radio of another make; the pull request was,
with a Kenwood NX-5200.

## 5. Tests

| Test | What |
|---|---|
| `tests/host/p25AesTest` | The LFSR both ways, the IV, the key stream against vectors from an independent AES implementation (OpenSSL), the offsets |
| `tests/host/p25EngineTest` | An encrypted call between two engines: every frame back with the key, none without it; no key, no MI, another algorithm: refused |
| `tests/host/radioCoreTest` (`test_p25_aes_tx`) | A stored channel: refused without key or reservation, then encrypted; a new MI each call and after a restart |
| `tests/host/p25p2Test` | A Phase 2 channel encrypted here: every frame back with the key, late entry, a key ID not held |
| `tools/bench/p25tool.py selftest` | Phase 1: `p25tool gen --aes-key` and `decode --aes-key`, late entry, no key and another key ID |
| DSD-FME | `p25tool gen --aes-key` decoded by DSD-FME with the same key gives the same audio as the clear call, sample for sample |
