<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 M17Forge contributors -->

# TETRA receive

On radios with `CONFIG_TETRA` ([radios](23-radios.md)) the radio listens to TETRA calls: networks (TMO) and radios that
talk without one (direct mode, DMO). It only receives. Encrypted calls are shown and never played, unless you have the
network's key ([below](#encrypted-networks)).

Listening to networks that aren't yours may be restricted where you live.

## The voice

The speech tables belong to ETSI and no image carries them. Before it installs, the web installer has a
step for them: it links to ETSI's free archive and puts the tables into your image on your own computer (choose the .zip
as it is, without unpacking it); it remembers them for the next update. You can go on without the voice. Without them the calls show but make no sound, and the radio says so. A filled image is for your own radio: don't pass it on.

On the command line: `tools/tetra_tables.py ETSI.zip --image IMAGE.bin -o FILLED.bin`, then install the filled image.

## Open it

- **Tools > TETRA**, or
- in the VFO, the quick settings' **Mode** after the last mode: it says **TETRA**, and Back accepts it. It starts on the
  last cell heard, or on the VFO's frequency where **Search > From the VFO** says so. Back again is the VFO, in FM.

The screen shows the network (country and network code), the carrier, how well it is received, the group talking and who,
or why a call isn't heard. Digits type a frequency. The context key shows the cell. PTT does nothing there.

Switched off with TETRA open, the radio starts in TETRA again, on the last cell. Back leads to the channel or VFO.

The green LED lights while a call plays.

**Cell during a call.** The radio looks for a better cell by itself when a call sounds bad for a few seconds. To ask
for it at once, turn the knob while the call plays: the screen says **Looking for a better cell**. The radio has one
receiver, so a moment of the call (about 100 ms a neighbor cell) is lost while it measures. With no better cell it
goes back to the call.

## Encrypted networks

A network that encrypts its air interface (TEA1, TEA2 or TEA3) is heard with its key, if you have it: nothing here finds
one. In the web Codeplug Editor, **Systems**, add a **TETRA** system with the network's **MCC** and **MNC**, then **Add
key**: the cipher (1, 2 or 3) and the 10-byte key (the cell's SCK or CCK). Write the codeplug to the radio. The radio
picks the key by the network it receives; the cell's info page says **Key TEA2** (or 1, 3) while it decrypts, **Wrong
key** when what it decrypts makes no sense. Direct mode encryption isn't there yet. Not tried on an encrypted network on
the air yet.

## Channels

A channel can be a TETRA one, in any zone beside FM and DMR: in the channel editor press **OK** on **Mode** until it
says **TETRA TMO** (a network's carrier) or **TETRA DMO** (direct mode) and set the RX frequency, or pick the mode in
the web Codeplug Editor. The channel's screen shows the carrier, the group talking and who. It hears the groups marked
in **Tools > TETRA**; opened on such a channel, the tool works on what the channel receives, and on closing it the
channel is as stored.

A network channel doesn't search for another network, but follows calls and cells as below. TETRA channels only receive;
scan and dual watch leave them out. Not tried on the air yet.

A codeplug from lyra XE1POC's firmware: its direct mode channels work here, its network channels don't (the number it
uses for them is POCSAG here).

## Networks

The radio looks for a network by itself: the cells it used last, then the whole band (about 25 seconds for 5 MHz). Then
it moves between cells as the network says. Under **OK > Search**:

| Row | Does |
|---|---|
| Search now | Looks again |
| Automatic | On: searches when TETRA opens and when the network is lost |
| From the VFO | Last cell: opening from the VFO goes to the last cell heard (or the last direct mode channel). VFO freq.: to the VFO's frequency. A frequency can be typed either way |
| Band | The band to search, by frequency: the base stations' bands (where the networks are) and the terminals' (380-390, 410-420, 450-460 and 870-876 MHz: direct mode and the terminals' side of calls). 870-876 and 915-921 MHz need **RX past bands** on a radio whose receive reaches them ([feature matrix](../feature-matrix.md)). **All**, after the bands: every band the radio receives, one after another, until a network answers (the network search skips the terminals' bands) (a few minutes round them all, so pick the band where you know it) |
| List the networks | Every network in the band (with All, in every band) with its level; OK on one goes to it |

A frequency you type or recall is kept: it doesn't search by itself until a cell was received there. The search steps
25 kHz and also tries 6.25 and 12.5 kHz either side of a strong channel, so carriers off the grid are found too.

## Direct mode

**OK > Mode** changes between network and direct. **Scan** goes round the direct mode memories or the band and stays on a
call until 4 seconds after it. Up or Down goes on.

## Memories

**OK > Memories**: 16, each with a name, the frequency, the mode and the marked groups. OK on an empty one saves what
is on now; on a stored one, goes to it. **#** renames, replaces or deletes.

The web Codeplug Editor has them too, on its **TETRA** tab: name, frequency, mode, and the groups (the pencil of a row).

## Groups and private calls

The options list the groups heard, also from other days (dim until heard again). OK marks
one, and it stays in the list when unmarked. **Add group**, or just digits, adds one by number, marked. The context key
removes the one selected; it comes back when heard again.
**Hear** chooses between all groups and the marked ones. Private calls are off until turned on.
