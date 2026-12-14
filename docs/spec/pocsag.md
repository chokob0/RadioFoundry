<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# POCSAG

POCSAG paging on a channel. The code is in three places:

- `core/pocsag/pocsag.c`: codewords, batches and messages.
- `core/pocsag/pocsag_engine.c`: the engine on an air interface session.
- `core/radio/radio_pocsag.c`: the radio core's side.

It is built with `CONFIG_POCSAG`, off by default and on where [feature-matrix.md](../feature-matrix.md) says
([build-config.md](../build-config.md)). It runs on the air interface ([air-interface.md](air-interface.md)) of an
air-framed mode, so it also needs `P25` or `NXDN`, and `DMR_SMS` for the message inbox and composer.

Memory: the engine (`pocsag_engine_t`) lives in the DMR vocoder's state block, which the vocoder lends while no DMR
voice runs (`hal_vocoder_t.lend`); only the page ring and the staged page are static. On a board whose modem is the HR_C6000 the
provider sends 1200 bit/s as four 4800-symbol/s symbols per bit (`AIR_FIT_RATE_QUAD`) and receives through the soft
modem on the FM copy.

Source: ITU-R Recommendation M.584-2, annex 1. Nothing here comes from another implementation.

State: tested on the host only. No page has been sent to or received from a real pager or transmitter (section 6).

## 1. Air interface

| Item | Value |
|------|-------|
| Modulation | 2-level FSK, NRZ |
| Deviation | ±4.5 kHz; a bit 1 is the lower frequency |
| Rates | 1200 bit/s (the channel mode); 2400 bit/s (engine only) |
| Channel | 25 kHz (`RADIO_BW_25K`) |
| Preamble | 576 bits of 1010... |
| Batch | sync codeword `0x7CD215D8`, then 8 frames of 2 codewords |
| Idle codeword | `0x7A89C197` |

The engine's modes are `pocsag_mode_1200` and `pocsag_mode_2400`. Each has two 24-symbol syncs, both made from the
first 24 bits of the sync codeword:

- **Upright.** This is the normal case.
- **Inverted.** It catches a receive path that turns the discriminator upside down. A batch found with the inverted
  sync is read inverted (`rx_inverted` counts them).

A batch is one 544-symbol frame of the framer. A missing sync ends the transmission (`lost_frames` 1).

### 1.1 Receive

The soft modem demodulates at 1200 symbols/s from the 8 kHz discriminator tap (`air_softmodem.c`). 512 bit/s
doesn't fit that tap rate (`rate_ok`): it isn't offered.

### 1.2 Transmit

A provider whose modulator runs at 4800 symbols/s takes a 1200 bit/s two-level profile with `AIR_FIT_RATE_QUAD`: the
framer sends each bit as four equal outer symbols (`air_framer_t.tx_rep`). The chip's RRC pulse only rounds the
edges (`AIR_FIT_SHAPE_APPROX`); which providers do is in [feature-matrix.md](../feature-matrix.md). 2400 bit/s uses `AIR_FIT_RATE_DOUBLED`, as NXDN at 4800 bit/s does.

## 2. Codewords

Each codeword has 32 bits:

- bit 31: the flag (0 address, 1 message);
- bits 30–11: 20 information bits;
- bits 10–1: BCH(31,21) check bits;
- bit 0: even parity.

The BCH generator polynomial is x^10+x^9+x^8+x^6+x^5+x^3+1 (`0x769`). `pocsag_cw_fix` corrects up to two bit errors
and refuses a word whose parity shows a third.

| Codeword | Content |
|----------|---------|
| Address | 18 high bits of the 21-bit RIC, then 2 function bits; the RIC's low 3 bits are the frame (0–7) it sits in |
| Message | 20 message bits |

## 3. Messages

| Function | Read as | Characters |
|----------|---------|------------|
| 0 | Numeric | 4 bits each, LSB first: `0`–`9`, `*`, `U`, space, `-`, `)`, `(` |
| 3 | Alphanumeric | 7-bit ITU-T T.50, LSB first |
| 1, 2 | Tone only | With message words they are read as alphanumeric |

These are the usual conventions; the standard leaves the function bits to the operator.

Transmitted pages are function 3. The last message word is padded: EOT, then zero bits for alphanumeric, and spaces
for numeric. On receive, trailing NUL to EOT and spaces are trimmed. A message word that can't be corrected keeps
its place and reads as `?`, and the page carries `errors`.

## 4. The channel

A channel of kind 12 (`CODEPLUG_KIND_POCSAG`, [channel-modes.md](channel-modes.md)) is stored like a dPMR channel:

- **Base record.** A DMR receive-only stand-in.
- **RIC.** Held in the record's own DMR ID field. 0 means every page heard.
- **Tag.** It has no parameter block. Its TX flag allows transmitting.
- **Frequency.** Simplex: TX is the RX frequency.
- **Rate.** 1200 bit/s.

The channel editor offers **POCSAG** on the Mode row after NXDN, where `radio_pocsag_fits`. It shows these rows:

- the ID row as **RIC** (at most 2097151; empty is **All**);
- RX only;
- Power and TOT once RX only is cleared.

## 5. The radio core

`radio_pocsag_take` runs a POCSAG channel in `RADIO_MODE_POCSAG`. The engine starts and stops like any air mode's
(`air_begin`, `air_stop`).

**Receive.** A page for the channel's RIC, or any page with RIC 0, goes into a 4-page ring on the provider's task.
The radio core's poll moves it to the message inbox: the RIC is the sender, the text is the message. Tone-only pages
carry no text and are dropped. A page heard holds `view.pocsag.rx` for 1 s; a scan stops there as on a played call.

**Transmit.** A message written in the composer on a POCSAG channel is a page: the number typed is the RIC. Group
messages are refused. It works like this:

1. `ui_svc_msg_send` sends `RREQ_POCSAG_PAGE`. Its arguments are the RIC and the channel's RX frequency; the text
   travels separately (`radio_req_pocsag_page`).
2. The radio core checks the request. It refuses it if the channel has changed, if it is busy, transmitting or
   scanning, or if `tx_check` denies TX.
3. Otherwise it stages the page and keys the transmitter as for PTT (`air_key`).
4. The engine sends the preamble and batches, and the transmission ends by itself.

PTT alone has nothing staged and is refused.

`view.pocsag.sent` and `view.pocsag.refused` count the results.

## 6. Tests

All are host tests (`tests/host`, `make run-pocsag`).

| Test | What it covers |
|------|----------------|
| `pocsagTest` | Codewords and their 1- and 2-bit correction. The batch layout. Pages sent through the engine on a 4800 symbols/s provider (`AIR_FIT_RATE_QUAD`) and an RRC pulse, a modeled 8 kHz discriminator tap with noise, the soft modem, the framer and the receiver, with both tap polarities, at 1200 and 2400 bit/s |
| `radioCoreTestPocsag` | A channel: only its RIC reaches the inbox, PTT is refused, a composer message goes out as a page the far radio hears, a request for another frequency is refused |
| `uiFlowTestPocsag` | The Mode row step, the RIC row and its limit, the save |

Still to check on a radio:

- the polarity on air (a bit 1 below the carrier) through the provider's modulator;
- reception of a real 1200 bit/s pager network, for example DAPNET on 439.9875 MHz.
