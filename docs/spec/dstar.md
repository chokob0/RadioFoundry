<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 M17Forge contributors -->

# D-STAR

D-STAR DV voice (digital voice, 4800 bit/s GMSK) on the VFO or a D-STAR channel. The code is in four places:

| File | What | License |
|------|------|---------|
| `core/dstar/dv_frame.c`, `dv_stream.c`, `dv_data.c`, `dv_engine.c`, `dstar_codeplug.c` | Header, frames, slow data, the receiver's bit stream, the engine on an air interface session, a channel's route | GPL-3.0-or-later, lyra XE1POC |
| `core/dstar/dstarVoice.c` | Voice frames to and from PCM, laid out as P25's voice path | MIT |
| `core/mbe/mbe2400*.c` | The 2400 bit/s MBE codec, whose 72-bit frame is D-STAR's voice frame ([mbe-2400.md](mbe-2400.md)) | MIT |
| `core/radio/radio_dstar.c` | The radio core's side | GPL-3.0-or-later |

It is built with `CONFIG_DSTAR`, off by default and on where [feature-matrix.md](../feature-matrix.md) says
([build-config.md](../build-config.md)). It turns `CONFIG_MBE2400` on and runs on the air interface
([air-interface.md](air-interface.md)).

D-STAR is a registered trademark of Icom Incorporated. M17Forge is not affiliated with or endorsed by Icom.

State: tested on the host only (section 6). Nothing has been sent to or received from another D-STAR radio yet.

## 1. Air interface

| Item | Value |
|------|-------|
| Modulation | 2-level GMSK, BT 0.5, ±1.2 kHz |
| Rate | 4800 bit/s |
| Channel | 12.5 kHz receive filter (6.25 kHz raster) |
| Preamble | 120 ms of 1010... (`air_session_tx_preamble`), then the 64-bit preamble and 15-bit frame sync |
| Header | 41 bytes with CRC, convolutionally coded, interleaved and scrambled to 660 bits |
| Voice frame | 72 bits voice, 24 bits slow data, every 20 ms |
| Superframe | 21 frames; frame 0 carries the data sync instead of slow data |
| End | 48-bit end pattern |

Bits go on air as dibits 01 (1) and 11 (0) at the outer level. On a board whose provider pulses the symbols with its
own filter the shape is approximate (`AIR_FIT_SHAPE_APPROX`). The soft modem takes a two-level Gaussian pulse as it
comes (no box sum) and allows a larger fit error for it (`Q_MAX_GMSK`).

The engine reads the received symbols raw (`air_session_ops_t.rx_chunk`), not through the framer: D-STAR finds its
own syncs in the bit stream (`dv_stream.c`).

## 2. Header

| Field | Sent |
|-------|------|
| MY | the M17 callsign setting, else the codeplug's radio name: letters and digits, one of each at least, up to 8 |
| Suffix | four spaces |
| UR | the channel's UR, blank: `CQCQCQ` |
| RPT1, RPT2 | the channel's; both blank, or the VFO: MY with module `B` and MY with `G` (`N0CALL  B`, `N0CALL  G`), or `DIRECT` when MY takes all eight characters |
| Flags | the repeater flag set unless RPT1 and RPT2 are `DIRECT` |

PTT is refused when MY is not a callsign (`RADIO_DSTAR_NO_SRC`).

A hotspot (MMDVM) takes only headers with the repeater flag, RPT1 its callsign and module (`N0CALL  B`) and RPT2 its
gateway (`N0CALL  G`); it logs any other as a "non repeater RF header" and drops it. The VFO's default route is the
user's own hotspot under their callsign, module B, the usual setup; a radio in simplex plays such a header the same.
A hotspot under another callsign or module, or a repeater, needs a D-STAR channel.

## 3. Channel

Kind 9 ([channel-modes.md](channel-modes.md)). The parameter block is UR, RPT1 and RPT2, eight ASCII characters each.
The web codeplug editor writes it (`mode_dstar.js`). The slow-data message sent is the kind's radio-wide record
(`CODEPLUG_KEY_MODE_SET` + 9), up to 20 characters.

## 4. Memory

The engine and the voice path (`radio_dstar_mem_t`) run in P25's idle block, as M17's: no RAM of their own beyond a
few counters. The codec runs in the audio callback, as P25's.

## 4.1 Transmit audio

The microphone reaches the encoder at about -47 dBFS RMS of speech at a normal distance, far under what the MBE model
codes as speech. Before encoding, each 20 ms block takes:

1. **Treble** (Settings > M17 / D-STAR / YSF > D-STAR treble, on by default; `settings_t.m17_can` bit
   `SETTINGS_DSTAR_FLAT` set for off): y = x - x[n-1] / 2, -6 dB at DC and about +5.5 dB from 1 kHz to 3 kHz against
   the lows. The idea is Jeff Gustafson's D-STAR treble tone (github.com/jeffgus).
2. **The mic AGC** M17 uses (`core/dsp/micagc.h`), following Settings > Mic AGC; off, a fixed +12 dB.
3. **The peak limiter** (`core/dsp/miclimit.h`).

Measured on air through an MMDVM hotspot and an XRF reflector, the frames decoded with mbelib against the gateway's
own announcements (-14 to -15 dBFS, 2-3.5 kHz at -10 to -13 dB of the speech):

| Build | Close up: level, 2-3.5 kHz | A palm's width away: level, 2-3.5 kHz |
|---|---|---|
| No AGC, no treble | -18 dBFS, -17 dB | -30 dBFS, -12 dB |
| AGC | -11 dBFS, -17 dB | -15 dBFS, -10 dB |
| AGC and treble | -11 dBFS, -9 dB | -13 dBFS, -3 dB |

The programming cable in the accessory jack disconnects the radio's own microphone: measure without it.

## 5. Receive

The receiver locks on the header's frame sync or, joining late, on two data syncs 21 frames apart; the header then
comes from the slow data. Voice frames queue for the audio callback, which starts playback after three. The caller's
MY shows on the call line.

## 6. Tests

| Test | What |
|------|------|
| `tests/host/dstarTest.c` | A transmission (preamble, header, 50 frames of encoded voice with a slow-data message, end) through the receiver; the header, frames, message and end come out and the voice decodes to the tone sent |
| `tests/host/dstarEngineTest.c` | A call from one engine to another through the air: GMSK BT 0.5 (a D-STAR radio) and RRC 0.2 (a DMR modem chip's pulse) at ±1.2 kHz, an 8 kHz FM tap with noise, the soft modem; header, 60 voice frames and end right up to noise 600 counts against an outer level of 2400 |
| `tests/host/dstarLateHeaderTest.c` | Late entry, the repeated header's CRC (lyra's) |

On air: VFO voice through an MMDVM_HS hotspot (WPSD), 0 % BER, header and late entry. Receive not yet
tried on air.
