<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 M17Forge contributors -->

# Receive voice leveling

Brings the decoded speech of every digital voice mode to one loudness, whoever talks. The code is `core/dsp/rx_agc.c`:
the leveler of RadioFoundry pull request #1008 by dbehnke (MIT), in the form zyphost's BourneAgainRadioFoundry gave it,
one choice for every mode. FM is outside it: its audio doesn't pass through the processor.

State: tested on the host only (section 4). Nobody has listened to it on a radio yet.

## 1. Where it runs

Each voice path calls `rx_level_start` when a call begins to play and `rx_level` on each 160-sample block (8 kHz) it
decodes, in the audio callback, before local beeps are mixed in and before the user's volume:

| `rx_agc_mode_t` | Voice path | Modes |
|---|---|---|
| `RX_AGC_AMBE` | `core/dmr/ambe/ambeVoice.c` | DMR, NXDN, dPMR, YSF DN, P25 Phase 2 |
| `RX_AGC_IMBE` | `core/p25/p25Voice.c` | P25 Phase 1, YSF VW |
| `RX_AGC_DSTAR` | `core/dstar/dstarVoice.c` | D-STAR |
| `RX_AGC_M17` | `core/m17/m17Voice.c` | M17 |
| `RX_AGC_TETRA` | `core/radio/radio_tetra.c` | TETRA |

Only one path plays at a time, so they share one state. A concealed block (a lost frame repeated) gets the gain but
teaches it nothing. With leveling off the block is left as decoded.

## 2. Choices

Settings > Sound > Voice leveling, kept in `settings_t.sound_flags` bits 1-3 (`SETTINGS_RX_LEVEL_MASK`):

| Choice | Name | Target, dBFS (RMS) |
|---|---|---|
| 0 | Off (the default) | none |
| 1 | Quiet | -33 |
| 2 | Normal | -27 |
| 3 | Loud | -21 |
| 4 | Very loud | -15 |

Never reorder them: the number is what is stored.

## 3. Controller

- A block under -55 dBFS is silence: the gain holds.
- The first 15 blocks of speech (300 ms) acquire, the gain moving up to 3 dB a block. After them the level is an energy
  average over 1.5 s of speech; the gain falls up to 1 dB a block and rises about 1 dB a second, within ±24 dB.
- A guard on each block's RMS keeps corrupt audio at the target while acquiring and 6 dB over it afterwards; peaks stay
  under -1 dBFS.
- The last ten callers' levels are kept in RAM, so a known caller starts at the right gain. The AMBE path knows the
  caller's ID; the others start from the last call's level in the same mode.

## 4. Tests

`tests/host/rxAgcTest.c` (from the same source): every target against inputs of -40 to -15 dBFS, a loud talker after a quiet start,
syllables, corrupt blocks and changes of target. `radioCoreTest` covers the setting.
