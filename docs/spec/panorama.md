<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
# RF panorama

**Tools > Panorama** (`CONFIG_PANORAMA`) shows the band around the channel's RX frequency: a spectrum of the
last sweep and, under it, a waterfall of the sweeps before. The radio has one receiver, so the panorama sweeps it:
one frequency at a time, its level read from the receiver's RSSI. Receive only. It follows the RF waterfall of the Signal
Tools experiments in lyra's firmware (GPL-3.0-or-later), which sweeps the receiver the same way; the code
here is new.

## 1. Sweep

| Item | Value |
|---|---|
| Bins | 64 (`PANO_BINS`), centered on the channel's RX frequency (bin 32) |
| Spans | 2.5, 5, 12.5, 25, 50, 100 kHz a bin: 160 kHz to 6.4 MHz wide (`pano_steps`) |
| A bin | tuned at one poll, its level read at the next (`RADIO_POLL_MS`, 25 ms) |
| A sweep | about 1.6 s (64 bins x 25 ms) |
| Out of band | a bin the board can't receive (`board_in_band`) is never tuned; it stays empty (level 0) and the sweep goes on in the same poll |
| Bandwidth | 12.5 kHz: wider steps sample the band, they don't cover it |

The engine (`core/pano/pano.c`) has no RTOS and no radio: `pano_tick(level)` stores the level of the frequency it
asked for last and returns the next one. A finished sweep is a row of the history, newest first (`pano_row`).

## 2. On the radio

`core/radio/radio_pano.c` runs the engine on the radio task.

- The screen on the UI stack asks for it (`ui_svc_pano_run`, request `RREQ_PANO`). The radio takes the receiver as
  the air interface bench does (`bench_enter`): the call stack lets go, PTT is refused, nothing plays. Leaving the
  screen gives it back and the channel is tuned again.
- Each poll while it runs: the receiver's status, `radio_pano_tick(rssi)`, and `rx()` on the frequency it returns.
- The rows live in the air modes' idle memory (`radio_air_mem.h`): no static RAM. At most 96 rows (6 KB).
- The UI's calls (`ui_svc_pano_view`, `_row`, `_set`) take a mutex; a new center or span from the UI is applied at
  the next poll and the history starts again.

## 3. Screen

| Part | What it shows |
|---|---|
| Title | **Panorama** and the width either side of the center (`+400k`) |
| First line | the cursor's frequency, its level in the last sweep (dBm) |
| Spectrum | a bar a bin, the last sweep, 60 dB from the row's lowest level up; the cursor as a line, the sweep's progress at its foot |
| Waterfall | the sweeps before, newest on top, six heat colors from the row's floor (few enough for a 16-color panel; ink and paper on a 1 bpp panel) |

| Key | Action |
|---|---|
| Up / Down, the knob | cursor a bin |
| 1 to 6, Left / Right | span (narrowest to widest), around the cursor |
| OK | center on the cursor |
| Back | leave; the channel comes back |

## 4. Tests

- `tests/host/panoTest.c`: the bins, the rows and the history, a band edge inside the span.
- `uiFlowTest`: the screen opens from Tools, the cursor, the span, Back.
- On the air (2026-12-22): a generated carrier 50 kHz from the center shows in its bin, the noise around it at the
  radio's floor (about -110 dBm).
