<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 M17Forge contributors -->
# SSTV receive

**Tools > SSTV** (`CONFIG_SSTV`) shows the pictures sent on the FM channel or VFO the radio receives. The radio keeps
receiving as before: the speaker plays the tones, PTT works. Receive only.

The decoder (`core/sstv`, GPL-3.0-or-later) is pure C with no RTOS, no radio and no heap. Its frequency estimator
follows `sstv_freq.c` of the Signal Tools experiments in lyra's firmware (GPL-3.0-or-later); the VIS
decoder, the line timing and the color conversion are new. Mode timings are from the published SSTV mode
specifications (JL Barber, Dayton 2000).

## 1. Modes

| Mode | VIS | Lines | Scan | Color |
|---|---|---|---|---|
| Robot 36 | 8 | 240 | 150 ms | Y, then R-Y or B-Y by turns (the separator says which) |
| Robot 72 | 12 | 240 | 300 ms | Y, R-Y, B-Y |
| Martin M1, M2 | 44, 40 | 256 | 446.4, 226.8 ms | G, B, R; sync first |
| Scottie S1, S2, DX | 60, 56, 76 | 256 | 428.2, 277.7, 1050.3 ms | G, B, R; sync before R |
| PD90, PD120, PD180 | 99, 95, 96 | 256, 496, 496 | 703.0, 508.5, 754.2 ms a pair | Y, R-Y, B-Y, Y: two lines a scan |

A header with another code is shown as heard (`last_vis`) and nothing is drawn.

## 2. Decoding

| Step | How |
|---|---|
| Audio | FM receive audio, 4 to 16 kHz (`fm_rx_audio.h`): the board's AFSK receive path or the PCM stream's FM tap, as APRS receive uses |
| Frequency | the DC taken out; the period between two zero crossings of the same polarity, interpolated to 1/256 sample; 900 to 2700 Hz, else none after 2 ms |
| VIS | 5 ms blocks: at least 150 ms of 1900 Hz, then at least 15 ms of 1200 Hz is the start bit. The leader's last 1900 Hz sample is the edge; each 30 ms bit is averaged over its middle 20 ms (1100 Hz a one, 1300 a zero, LSB first, even parity) |
| First line | 300 ms after the edge (plus Scottie's 9 ms starting sync) |
| Pixels | each estimate goes to the pixel its time falls in; a pixel is its estimates' mean (1500 Hz black, 2300 white), or its left neighbor's when none fell in it |
| Sync | the samples at 1050-1350 Hz within 3 ms (plus 0.5 % of the line) of where the sync should be: their mean against the pulse's middle is the error. Half of it moves the line's start, 1/8 its length, which follows the sender's clock within 1 % (no slant) |
| End | the last line, or 12 lines in a row without a sync (the signal stopped): the picture stays, the next header starts another |
| Color | YCbCr full range, BT.601 coefficients; stored as RGB332 with a 4 x 4 ordered dither |

## 3. On the radio

`core/radio/radio_sstv.c` runs in the radio task, called each poll after APRS.

- It runs while the screen is on the UI stack (`ui_svc_sstv_run`) and the radio receives FM: not TX, not the hotspot,
  not AM or broadcast, not a held receiver (TETRA, the panorama), not an APRS transmission.
- APRS receive gives the audio up while the screen is open (one user at a time, `fm_rx_audio_start`).
- The decoder and the picture live in the air modes' idle memory (`radio_air_mem.h`): 160 x 120 where the block has
  room, else 120 x 90. With SSTV built the block is at least `RADIO_AIR_TOOL_BYTES` (16 KB). A tune to anything but
  FM lets it go first (`radio_sstv_release`, from `tune`), and the picture is lost.
- While it listens the receiver doesn't sleep (battery saving) and the squelch closes as late as for APRS.

## 4. Screen

| Part | What it shows |
|---|---|
| Title | **SSTV** and the mode of the last picture |
| Status | why it can't listen (not FM, a digital mode holds the memory, no receive audio), "Listening for a picture", or the lines received; the audio's frequency |
| Picture | as large as fits at 4:3. A 16-bit panel shows the 256 colors; a 16-color panel dithers them to the 8 corners of the color cube, leaving the rest of its palette to the UI; a monochrome one to ink and paper |
| OK | end the picture coming in and listen for the next |

## 5. Tests

- `tests/host/sstvTest.c`: each mode from audio made from the specifications here (color bars): clean; quiet with
  noise and the sender's clock 0.4 % slow; 9146 Hz with noise and the clock 0.3 % fast. The mode, the bars' colors
  and the slant (an edge within 2 pixels top to bottom); an unknown header; a signal that stops.
- `uiFlowTest`: the screen opens from Tools, OK, Back.
- On the air (2026-12-22): Robot 36 and Martin M1 from a generated FM signal, received and drawn with no slant.
