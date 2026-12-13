<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# OOK remote controls

`CONFIG_OOK` (core/ook, core/ui/ui_ook.c): the radio sends the fixed codes of common short-range remote controls
(garage doors, lamps, relays). A code is stored in a named memory and sent with PTT. Which radios have it:
[feature-matrix.md](../feature-matrix.md).

## 1. On air

On-off keying of a plain carrier. A frame is a code's chips, each `te_us` long (100 to 2000 µs), followed by a sync.
The frame repeats while PTT is held.

| Protocol | Symbols | Symbol in chips (1 = carrier on) | Sync |
| --- | --- | --- | --- |
| EV1527 | 24 bits (20 address, 4 data) | 1 = `1110`, 0 = `1000` | `1` then 31 × `0` |
| PT2262 | 12 trits | 0 = `10001000`, 1 = `11101110`, F (open) = `10001110` | `1` then 31 × `0` |
| Binary | 1 to 32 bits | as EV1527 | as EV1527 |

The longest frame is 160 chips (32 bits). The first symbol sent is the code's most significant one.

## 2. Frequencies

A memory uses one of the carriers fixed-code remotes are built for (`ook_freqs`, the frequencies of their SAW
resonators): 418.000, 433.420, 433.920 and 433.930 MHz. The editor offers only those inside a band the board can
transmit on. 433.930 MHz is there for remotes at the top of 433.920's tolerance.

## 3. Sending

| Step | What happens |
| --- | --- |
| Arm | OK on a memory in Tools > OOK remote (`radio_req_ook`). Leaving the screen disarms |
| PTT down | The radio leaves the channel and keys FM on the memory's frequency, on the board's lowest power level, with no tone |
| 30 ms later | `hal_radio_t.ook_start` starts the frame; the board keys the carrier chip by chip from a timer interrupt |
| 10 s (`OOK_TX_MAX_MS`) | The carrier stops and the screen says to release PTT. Nothing more is sent until PTT is released |
| PTT up | `ook_stop`, the transmitter off, the channel tuned again |

The board's driver has its own limit of 10.5 s per `ook_start`, in case the radio core stops polling: past it the
carrier stays off until `ook_stop`.

A board keys the carrier with a switch faster than its PA's power loop (tens of microseconds). A PA that turns off later
than it turns on shortens each pulse's last chip and lengthens the gap after it by the difference.

## 4. Memories

16 memories in the codeplug settings area, key `0x1E00` + slot ([codeplug-settings.md](codeplug-settings.md)).

| Byte | Field |
| --- | --- |
| 0 | Record version, 1 |
| 1 | Protocol: 0 EV1527, 1 PT2262, 2 binary |
| 2 | Symbols: 24, 12 or 1-32 |
| 3-4 | Chip length in µs, little-endian |
| 5-8 | Frequency in Hz, little-endian |
| 9-12 | Code, little-endian. PT2262: two bits a trit (0, 1, 2 = F), the first trit highest |
| 13-14 | Reserved, 0 |
| 15- | Name, up to 8 bytes, no terminator |

A reader takes longer records (fields appended later) and fixes fields out of range (`ook_mem_valid`). Nothing is
written to another firmware's codeplug.
