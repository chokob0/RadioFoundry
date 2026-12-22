<!-- SPDX-License-Identifier: MIT -->

# TETRA receive

Status: runs on the boards with the HR_C7000 wide tap ([the matrix](../feature-matrix.md); [On the wide tap](#on-the-wide-tap)), behind `CONFIG_TETRA`, on by default there only. No other board
feeds it samples (the screens say "Not on this radio"). Receive only. Voice needs ETSI's tables, which are not in this repository nor in any image it publishes ([Voice](#voice)).

Encrypted calls are shown, never followed or played, unless the network's key is put in ([Air interface
encryption](#air-interface-encryption)). Private (individual) calls are off until turned on. Message contents and
positions are not read.

| File | Does | State (Arm) |
|---|---|---|
| `core/tetra/tetra_fm.c` | Symbols from an FM discriminator | 212 B |
| `core/tetra/tetra_dl.c` | Trunked downlink: bursts, cell, time, clear signaling | 1104 B |
| `core/tetra/tetra_burst.c` | Direct mode: single bursts from the discriminator | 1148 B |
| `core/tetra/tetra_dmo.c` | Direct mode: channel, calls, clear signaling | 1208 B |
| `core/tetra/tetra_code.c` | Channel decoding both modes use | |
| `core/tetra/tetra_tea.c` | TEA1, TEA2, TEA3 key streams, the mixing of a key the user has (TB5, TB6), the encrypted addresses (TA61) | |
| `core/tetra/tetra_follow.c` | Group filter, private calls, call following, roaming | 632 B |
| `core/tetra/tetra_speech.c` | Speech channel: a traffic timeslot to two speech frames | (the parser's 368 B of survivors) |
| `core/tetra/tetra_acelp.c` | Speech decoder, 137 bits to 240 samples | 528 B |
| `core/tetra/tetra_tables.c` | The image's room for ETSI's codebooks | 8976 B of flash |
| `core/tetra/tetra_rx.c` | All of these as one receiver, what the screens show, the groups heard | 4.2 KB with them, one mode at a time |
| `core/radio/radio_tetra.c` | On the radio: the session, its task, the speaker, what is kept across power off | In M17's, D-STAR's and YSF's shared block |
| `core/ui/ui_tetra.c` | Tools > TETRA (`CONFIG_TETRA`) | |

Together about 20 KB of flash, 9 KB for the codebooks and 4 KB for the screens (C-SKY).

## Air interface encryption

A network's, with a key the user has: the cell's static cipher key (class 2) or common cipher key (class 3), and which
of TEA1, TEA2 and TEA3 the network uses (EN 300 392-7). Nothing here finds a key. Direct mode's (EN 300 396-6) is
not there yet.

The key is put in with the Codeplug Editor: a system of type 14, TETRA ([channel-modes.md](channel-modes.md) 4),
whose identity is the network's MCC and MNC (4 octets: two 16-bit little endian numbers, 10 and 14 bits used), with
a traffic key (5.4) for the cipher the network uses: algorithm 1 TEA1, 2 TEA2, 3 TEA3, key ID 0, 10 key octets. No
channel names it: when the receiver reads a cell's MCC and MNC the housekeeping task looks for such a system and gives
its key to the receiver (`tetra_rx_key`); none, none is used. Tools > TETRA's info page shows it in its Encryption
row: "Key TEA2", "Wrong key" while what it decrypts makes no sense, else whether the cell offers encryption. Keys are
secrets as every traffic key is (channel-modes.md 8).

| | |
|---|---|
| Key stream | A new one for each timeslot: the key changed by TB5 for the carrier, location area and color code; the timeslot, frame, multiframe and hyperframe as the initial value. Only as many bits as are used |
| Hyperframe | From SYSINFO, counted on at each multiframe 60. Until the first SYSINFO with it, nothing is decrypted |
| Signaling | MAC-RESOURCE from after its channel allocation flag, MAC-FRAG whole, MAC-END from after its flag, but the fill bits; the key stream starts again with each TM-SDU, at bit 216 in a second half slot (6.4.2.2) |
| Addresses | An encrypted PDU's SSI is its ESI: TA61 with the same key gives it back, for the group filter and the screen |
| Speech | Encrypted before the channel coding: the two frames take KSS 0 to 273, B1 of the first first; the second alone takes 216 to 352 when the first half slot is stolen. A call's traffic is encrypted when the PDU that gave its usage marker was |
| The wrong key | Seen in what it decrypts: an MLE protocol discriminator or a CMCE PDU there isn't. After about 20 such PDUs the key is taken as not the cell's (the view's `key_bad`), and the receiver goes on as without one until what it decrypts makes sense again for a while |
| Cost | About 1000 rounds of the cipher for a whole timeslot, 650 for speech |

Checked on a computer (tetraTest, tetraVoiceTest, tetraTeaTest): the ciphers and TA61 as TETRA_crypto's on 20 000
keys and its vectors; a made-up encrypted cell with each of the three ciphers, its signaling, fragments, addresses
and key streams, and with no key, the wrong cipher and a key a bit off. No encrypted network has been received yet:
the order of the speech bits under the key stream is the standard's as read here, not yet checked against one.

## What a radio has to give

| | Needed |
|---|---|
| IF filter | 25 kHz. 12.5 kHz doesn't work |
| Samples | The discriminator at 24 to 48 kHz, 32 kHz tested. 8 kHz can't carry 18000 symbols/s |
| Band | Flat to about 9 kHz, or to about 6 kHz with the board's inverse as `eq` (16 taps, noise 45 dB down) |
| Low end | A high-pass at 20 Hz costs little, 50 Hz some blocks, 100 Hz most |
| Scale | Counts per kHz known to within 10 % |
| Carrier offset | Up to 2 kHz |

Direct mode takes 24 to 36 kHz (its ring of samples holds no more).

Measured on a recorded cell turned into discriminator samples on a computer. The scale has to be known because the
phase is kept modulo one turn: where the envelope passes next to zero, a discriminator counts a whole turn too many
(7 % of the symbols in the recording), and only a known scale makes that vanish.

## On the wide tap

The samples are the HR_C7000's wide tap ([modem-hrc7000.md](modem-hrc7000.md) 10.5). Its path turns the discriminator
upside down and loses 9 dB at 9 to 10 kHz; the board's `wide_eq` (16 taps, fitted on recordings of two
carriers of a real network) undoes both and leaves 1200 counts/kHz.

| Choice | Why |
|---|---|
| `radio_tetra` borrows the memory block of M17, D-STAR and YSF, its task's working stack included (`on_stack.h`) | The RTOS heap has about 13 KB left. None of those modes runs meanwhile |
| The radio core holds the channel and refuses PTT | Receive only, and the modem's clocks are changed |
| Task priority 4, above the input task | The keypad shares the display's bus: a key scan waiting for it lends the UI its priority for a whole redraw. Below it, the receiver stopped for 80 ms, longer than its queue of 64 |
| No 64-bit products in `tetra_fm.c`'s filter and interpolator | The demodulator took 41 % of the processor with them, 17 % without |

| Measured on one radio | Result |
|---|---|
| A real network at about -60 dBm, 90 s | 3069 blocks with a right CRC, 1 wrong; no samples lost; moves to the main carrier by itself |
| A recorded cell with noise added, through a model of the tap (on a computer), 12 and 10 dB | 98 and 84 % of the blocks with soft decisions (73 and 32 % before them), 95 and 92 % of the speech |
| Direct mode at 433.5 MHz from a signal generator (an SDR), one call with two overs | 404 speech frames, as many as on a computer. Through a repeater, a gateway and both: 400, 404, 400 |
| Processor | A third with no call, about half with one |
| After leaving | FM receives, and the audio clock divider is back |

Not checked: how the voice sounds, the carrier offset it takes, other units, DMR, M17 and beeps after a session.

## Direct mode (DMO)

Radios that talk to each other without a network, on one channel (EN 300 396-2 and -3). Tools > TETRA has the choice,
`tetra_rx_start_direct` starts it. The group filter, the private calls and the voice are the network's.

| | |
|---|---|
| Finding it | Each transmitter keys up for a timeslot at a time with its own offset, so there is no loop to keep locked. A synchronization burst has 32 symbols at one steady frequency: that gives the timeslots and the offset. Then every timeslot is tried until 4 s of nothing |
| Late entry | From the synchronization bursts in frames 6, 12 and 18: up to 0.4 s late |
| Repeater, gateway | Shown with its address. The call is read on its master link only, so the speech isn't heard twice |
| Encrypted | Shown, not played. With the signaling encrypted whole there is no group: "Hidden call" |
| A network's channel | Said on the screen: nothing to hear there in this mode |
| Not read | Messages, fragments |

Against an independent generator (libtetra), five set-ups (direct, repeater types 1A and 1B, gateway, gateway and
repeater), about 200 traffic timeslots each, on a computer:

| Signal to noise in 25 kHz | Result |
|---|---|
| 25 and 15 dB | As portapack-tetra, which works on I/Q |
| 10 dB | Direct: 94 % of the timeslots (I/Q 98 %). The others 97 % or more. Soft decisions, and more errors taken in the training sequence where a burst is due |
| 8 dB | Much worse than I/Q: a discriminator costs 2 to 3 dB |
| Noise alone for 2 minutes, a network's recordings | No call |

## Following

- **Groups**: up to 32, none means all. A call being heard isn't cut by another one: with several on the carrier's
  timeslots, the others wait until it has been gone for 1.2 s. The screen stays with one call the same way.
- **Private calls**: off at first. On, with no groups set, every clear one. With groups, only when one of its two radios
  has talked in one of them since they were set: the call itself names no group. The last 32 such radios are kept, in
  memory only. One announced before it has a channel (it rings first) is known as private from the announcement.
- **Calls on another carrier**: the receiver goes to the carrier of a wanted call and comes back 3 s after its usage
  marker last shows. A call just left isn't followed again for 8 s.
- **Main carrier**: started on another carrier of the cell, it moves to the main one, where calls are announced.
- **Neighbors**: those of each D-NWRK-BROADCAST (a cell names up to 7 at a time, some names more over several) are
  kept, the last broadcast's first, up to 12 (`tetra_dl_neighbors`); another cell starts the list again.
- **Roaming**: it measures the neighbors when many blocks fail (at most every 20 s, 10 s when a third fail), and
  every 3 minutes otherwise. During a call, its pauses between turns too (10 s after the last), only when the cell is
  being lost: not a block good for 2 s in a row (a few good ones, 13 % for 3 s indoors, come and go within a call).
  While none is good it measures every 3 s, in a call too, with the fast reselection's margin. It moves if the best
  one beats this cell by the network's own hysteresis, or 6 dB when the network sends none.
- **In a call** (on its carrier or the main one), the neighbors are measured too when:
  - the user asks: the knob on the TETRA screen while a call plays (`tetra_follow_reselect`, debug link
    `tetra.asked`);
  - the call's speech is bad: a third of its frames lost or in error for about 3 s (`tetra_follow_speech`, from
    `tetra_rx`; stolen halves aren't counted). At most every 10 s, doubled by each measurement that found nothing
    better (`tetra.speech_asked`, `tetra.speech_weak`).

  The margin is the network's fast reselection one (the weak cell's). With none better it goes back to the call's
  carrier; a neighbor costs about 100 ms of the call. A long call in a car never leaves the 10 s pause the measurement
  between turns waits for.
- **On another carrier of the cell** (a search can end on one: it sends the cell's SYSINFO but no call is announced
  there): to the main carrier, out of a call; one that didn't answer is tried again every minute.
- **Measurements that find nothing better** double the wait, up to 3 minutes; the cell 10 dB weaker than at the
  last one (its level averaged over about 8 s: indoors it swings 15 dB second by second) starts it again. Indoors a
  weak cell was measured every 10 s, deaf a moment each time.
- **Cell lost**, no burst or no good block for 6 s: the neighbors in turn, the strongest at the last measurement
  first, then the last cell, then `TETRA_LOST`: the owner searches the band.

## Searching

`core/tetra/tetra_scan.c` runs over the receiver: its owner calls `tetra_scan_tick` in place of `tetra_rx_tick`.

| Search | Does |
|---|---|
| A network | The six cells used last that lie in the band (a cell of a band used before is not tried), then the band: every channel's level, then the ones 8 dB over the floor, the strongest first. It stays on the first that says who it is; from there the follower roams as the cell says (above). Automatic (the default): when TETRA opens, and again when the cell is lost |
| The list | The same, the whole band, keeping each cell found: network, carrier, level |
| Direct mode | Memories or the band, round and round. It holds on a direct mode burst until 4 s after the last; networks' carriers are left out. Up and Down go on |

The bands are ETSI's pairs, where the radio tunes them, every 25 kHz. Before a strong channel is tried, it is measured
6.25 and 12.5 kHz either side (a cell's carrier offset) and tried on the strongest of the five. The
base stations' (downlinks): 390-395, 395-400, 390-400, 420-430, 460-470 and 915-921 MHz. The terminals' (uplinks:
direct mode channels and the terminals' side of a call, never a cell): 380-385, 385-390, 380-390, 410-420, 450-460 and
870-876 MHz. The choice goes through them by frequency. The stored choice keeps the numbers of the first six (as
portapack-tetra's); 870-876 and 915-921 MHz need a radio that tunes them, or its receive past the rated bands. **All** (`TETRA_BAND_ALL`, after them; never the default) is every band the
radio tunes except one inside another (390-395 and 395-400 inside 390-400), one after another
(`tetra_scan_set_bands`): a network search and the list leave the uplinks out (unless only uplinks are left); a network search tries the cells used last whatever their band, then each band in turn
until one answers, and the known cells again each time round; the list goes through every band; a direct mode scan goes
round each band twice (the levels, then the strong channels) before the next. A frequency typed, recalled or taken from the VFO stops the search, and there is none by itself until a cell was kept there.

## Memories

16, in the codeplug's keys 0x1E10-0x1E1F ([codeplug-settings.md](codeplug-settings.md)), so they go with its backups.
`tetra_mem_encode`, little endian: version 1, flags (bit 0 direct mode, 1 marked groups only, 2 private calls), the
frequency (32 bits), the name (12 bytes), the count, then up to 32 marked groups of 24 bits.

## Channels

Kinds 13 (direct mode) and 14 (a network's carrier) of [channel-modes.md](channel-modes.md) 4 are the radio core's mode
`RADIO_MODE_TETRA`, run as the other modes on the air interface: tuning the channel opens the receiver on its frequency
and leaving it closes it (`radio_tetra_channel`, `radio_tetra_end`). The record's RX frequency is all it holds. It is
receive only, never a scan stop nor a dual watch channel. A network channel doesn't search; it follows a call to its
carrier and moves to a neighbor cell as the tool does. The filter, the marked groups and private calls are the tool's.
Tools > TETRA on such a channel shows the channel's receiver; when it closes the channel is tuned again as stored. The
tool's own mode and frequencies are kept apart meanwhile and are what is saved.

## Bursts not seen

The downlink sends a burst every timeslot. A training sequence lost in noise doesn't stop the count: up to 4 in a row,
the burst is read where the cadence puts it, the CRCs saying whether it was one, and such a burst's bad block doesn't
count against the reception. Measured on a recorded cell with noise added, through the model of the wide tap: at 8 dB,
59 good speech frames instead of 43, as many blocks; at 10 dB and above the same.

Past 4 the count goes on for a multiframe (72 timeslots, 1 s), the call's timeslots filled in as they come. A training
sequence found again within 16 bits of it keeps the time; one further off gives it up until a sync burst. Before, the
time went with the fifth burst lost: no timeslot was filled in after it and the call's were known again only at a sync
burst, up to a second later, a hole in the speech that ran the queue to the speaker dry.

## Voice

The decoder is mbelib-neo's (GPL-2.0-or-later), made smaller. It needs two codebooks (8960 bytes: line spectral pairs
and gains) that exist only as data in the archive ETSI attaches to EN 300 395-2. They are ETSI's and nobody has given
leave to pass them on, so:

- The repository and the published images have an empty room for them (`tetra_tables_room`). Without them calls are
  shown, not heard, and the radio says why: a page each time Tools > TETRA is opened (what is missing, how to add it),
  "No sound: no tables" under a call that would be heard, and the Voice row of the network page, which opens the page.
- You download the archive from ETSI, under ETSI's terms, and `tools/tetra_tables.py` copies the numbers into your image:

```sh
tools/tetra_tables.py en_30039502v010303p0.zip --image rfoundry.bin -o rfoundry_tetra.bin
```

The web flasher does the same in the browser (`site/static/js/flasher/tetratables.js`): when the image has the room, a
step before the install one asks for ETSI's .zip, or to go on without the voice. Nothing is uploaded, and the browser keeps the tables, so an update fills its image
without asking. While no board plays the
voice the linker drops the room, so no image has it and nothing is asked. Tested with an image linked with the room
kept (the same output as the Python tool), not in a browser with a radio.

A filled image is for your own radio. Its hash on the About page is not the release's.

| Checked against | Result |
|---|---|
| mbelib-neo, which decodes ETSI's conformance stream bit for bit | 200,000 made-up frames, with and without losses: the same samples |
| portapack-tetra's speech channel decoder | 200,000 made-up timeslots and a recorded cell's: the same |

Frames with a wrong CRC carry the last good one on and fade. Work is a guess from a faster processor: a fifth of an
84 MHz one at worst. On the HR_C7000's CK803S a frame takes about 3.3 ms, a tenth.

A timeslot of the call that brings no speech (its burst not seen, both halves signaling, an access assignment with
errors) is filled in: two bad frames, that keep the sound's timing, three timeslots in a row at most
(`tetra_dl.c`, `fill`). An access assignment with errors on the call's own timeslot is taken as the call's; the speech's
CRC decides. Without this the 60 ms are missing in the queue to the speaker, which runs dry later in the call. The queue
starts two audio blocks after it has two timeslots, since frame 18 brings none. The debug link's `tetra` section counts
frames made up (`voice_bad`), timeslots filled (`voice_fill`) and holes heard within a call (`voice_cut`), and
`trail` has a character a timeslot (`tetra_rx.h`). Speech frames without their bits before a turn's first good one don't
play; after it one is carried over at half the level, and the rest of a run are silent. A run that begins in speech, not
stolen, fades out instead: two frames whole (the decoder's own fading), then half and a quarter of the level, then
silence. At a good level a wide tap (an FM discriminator) loses a timeslot or two now and then; silenced, they were holes of 30 to 90 ms,
heard as blinks.

## Screens

| Screen | Shows |
|---|---|
| Tools > TETRA | Network, carrier, share of blocks received right in the last second, the group talking and who, else why a call isn't heard (encrypted, private, not marked), the last group heard, the filter |
| Digits | A frequency to go to, in either mode |
| VFO, quick menu, Mode | After the last mode: TETRA, opened by Back (as any mode is accepted) on the VFO's frequency. Back is the VFO, in FM |
| OK: options | Network or direct mode, the search or scan, the memories, hear all or only the marked ones, private calls, then up to 32 groups: marked ones by number, the rest latest first. OK marks one, digits add one not heard yet. The groups heard are remembered, dim until heard again |
| PTT | "TETRA: receive only" |
| Context key: info | Color code, area, carriers, level, offset, air interface encryption, neighbors. Direct mode: the repeater or gateway, the caller's network, carrier, level, offset |

An open TETRA screen is noted at power off only and opens again at start-up, which clears the note: a restart TETRA
itself caused ends on the channel. The mode, a frequency for each, the filter, the private calls choice and the marked groups are kept across power off
([settings-store.md](settings-store.md) 2.2). With no mark left, the filter goes off. `tetra_rx_view` fills everything from the receiver's task; a board's part is
`rx_wide_start` (`hal/hal_baseband.h`) with its scale and inverse; without `CONFIG_TETRA` the screens' calls are stubs.

## Tests

`make -C tests/host run-tetra`: `tetraTest` codes, modulates and receives a made-up cell and feeds the parser blocks of
noise with a right CRC. `tetraFollowTest` drives the follower over made-up cells, `tetraScanTest` the searches and the memories' stored form, `tetraRxTest`
the view and the list of groups, `tetraDmoTest` made-up direct mode calls on the air and through the receiver,
`tetraVoiceTest` the speech channel and the decoder with made-up codebooks. The screens are in the simulator's gallery (`tetra_*`).
`make -C tests/host run-tetrach` (`radioCoreTetraTest`): the radio core on TETRA channels, over a stub of the receiver.
