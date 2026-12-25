# M17Forge

**M17, D-STAR, YSF, dPMR, POCSAG and OOK remotes for the TYT MD-UV380 and similar radios, and TETRA (receive only,
RX) on the Baofeng DM-32UV.** M17Forge is
[RadioFoundry](https://github.com/radiofoundry/radiofoundry) (free multi-mode firmware: DMR, FM, P25, NXDN and more)
with new modes added:

| Mode | What it is | VFO | Channels | Through a hotspot | How it works |
|---|---|---|---|---|---|
| **M17** | Open digital voice, Codec 2 3200 | ✅ | ✅ | ✅ reflectors and echo | [Codec 2](https://github.com/pyopower/codec2-rforge) in software on the radio's own CPU: no extra hardware |
| **D-STAR** | DV voice, 4800 bit/s GMSK | ✅ via your own hotspot | ✅ UR, RPT1, RPT2 | ✅ reflectors, echo | Frames and engine by lyra XE1POC (GPL-3.0); RadioFoundry's 2400 bit/s MBE codec in software |
| **YSF** (System Fusion) | DN, V/D-1 and VW voice, DG-ID | ✅ | ✅ DG-ID, data type | ✅ rooms, **WIRES-X** from the radio | Frames, FEC, engine and WIRES-X by lyra XE1POC (GPL-3.0); voice through the radio's DMR vocoder |
| **dPMR** | Mode 1 voice (ETSI TS 102 658) | ✅ | ✅ | — | On the NXDN engine; late entry |
| **POCSAG** | 1200 bit/s paging | — | ✅ RIC | — | Pages land in Messages; messages go out as pages |
| **OOK remote** | Fixed-code 433 MHz remotes | — | 16 memories | — | Garage doors, lamps, sockets (EV1527, PT2262, binary) |
| **TETRA** (DM-32UV, receive only) | Networks (TMO) and direct mode (DMO), unencrypted calls | ✅ | 16 memories | — | Demodulator, protocol and speech decoder in software; the voice needs a free file from ETSI ([below](#using-tetra-dm-32uv)) |

One callsign serves M17, D-STAR and YSF (**Settings > M17 / D-STAR / YSF**). In the VFO, **\*** (quick settings)
**> Mode** steps FM, DMR, P25, NXDN, dPMR, M17, D-STAR, YSF, and TETRA on the DM-32UV. Every image carries every mode
its radio can run: nothing to choose when installing.

It is not an official RadioFoundry release.

### 🌐 [Install it from your browser: pyopower.github.io/M17Forge](https://pyopower.github.io/M17Forge/)

| | |
|---|---|
| **[Web installer](https://pyopower.github.io/M17Forge/flash/)** | Chrome or Edge, radio on USB. Backs up the radio first, installs, updates, and can put the original firmware back |
| **[Codeplug editor](https://pyopower.github.io/M17Forge/codeplug/)** | Channels, zones, contacts, DMR ID database |
| **[Releases](https://github.com/pyopower/M17Forge/releases)** | The firmware images, for the [command line tool](docs/user/02-installing.md) |

Your files never leave your computer: the installer and the tools send nothing to any server.

## Radios

| Radio | M17 | D-STAR | YSF | dPMR | POCSAG | OOK remote | TETRA RX | Tried on air |
|---|---|---|---|---|---|---|---|---|
| TYT MD-UV380 / MD-UV390 / Retevis RT3S (5 W) | ✅ | ✅ | ✅ | ✅ | ✅ | ✅ | — | ✅ M17 voice through a hotspot to an M17 echo; dPMR TX and RX against an SDR; OOK with a real lamp receiver; D-STAR and YSF voice and WIRES-X through an MMDVM hotspot. ⚠️ POCSAG not yet |
| TYT MD-UV390 Plus (10 W) | ✅ | ✅ | ✅ | ✅ | ✅ | ✅ | — | same firmware as the 5 W radio |
| Baofeng DM-1701 | ✅ | ✅ | ✅ | ✅ | ✅ | ✅ | — | ⚠️ partly: users report D-STAR and YSF receive; transmit on stored channels fixed in v26.12.9 |
| TYT MD-9600 | ✅ | ✅ | ✅ | ✅ | ✅ | — | — | ⚠️ not yet: built and checked only |
| Baofeng DM-32UV | ✅ | ✅ | ✅ | ✅ | — | — | ✅ | ✅ DMR, M17 (to an echo and back), YSF and D-STAR through MMDVM hotspots. TETRA: a real network with voice, and direct mode against an SDR, on one radio. P25 and NXDN too, once the radio and the hotspot agree on the frequency (below) |

Other RadioFoundry radios get the rest of RadioFoundry, without M17. If you try a DM-1701, an MD-9600 or a DM-32UV,
please tell us how it went in [Issues](https://github.com/pyopower/M17Forge/issues).

## Before you transmit: your callsign

M17, D-STAR and YSF send your callsign in every call, so **they need one before PTT works**. Without it the radio
receives normally but PTT shows **NO TX** and "No callsign: Settings > M17 / D-STAR / YSF". DMR does not use it (it
sends your DMR ID).

- **Where**: open Settings (**OK**, **7**, or **\***, **0**), go down to the last group, **M17 / D-STAR / YSF**, then
  **Callsign**. Type it with the keypad, **OK** saves. One callsign serves the three modes.
- **Or** put your callsign as the radio name in the CPS or the codeplug editor: the radio uses the radio name when the
  setting is empty. Letters and digits only: a name such as "John" or "DM-1701" is not a callsign and is refused.

The other rows on that page are for M17 only: **Destination** (`@ALL`, a reflector module, `ECHO`), **TX CAN** (match
your M17 hotspot or repeater; MMDVM's default is 0) and **RX CAN** (**Any** hears every CAN).

### A basic setup: your own MMDVM hotspot

An example with the callsign `N0CALL` and a simplex hotspot on 433.450 MHz (use your own callsign and the hotspot's
frequency):

| What | Where | Value |
|---|---|---|
| Your callsign | Settings > M17 / D-STAR / YSF > Callsign | `N0CALL` |
| M17 | VFO at 433.450, **\*** **> Mode** to **M17** | Destination `@ALL` (or `M17-XXX A`), TX CAN as the hotspot (0 by default) |
| D-STAR from the VFO | VFO at 433.450, **\*** **> Mode** to **D-STAR** | Nothing else: RPT1 `N0CALL B` and RPT2 `N0CALL G` are filled in for you |
| D-STAR channel | Codeplug editor, Mode **D-STAR**, RX and TX 433.450 | URCALL `CQCQCQ` (or empty), RPT1 `N0CALL B`, RPT2 `N0CALL G`: the hotspot's callsign and its D-Star module (Pi-Star / WPSD: D-Star RPT1 Callsign) |
| YSF from the VFO | VFO at 433.450, **\*** **> Mode** to **YSF** | Nothing else: DN to ALL, DG-ID 0 |
| YSF channel | Codeplug editor, Mode **YSF**, RX and TX 433.450 | DG-ID 0, Data type DN |

The hotspot needs the mode enabled and, if its RF access is limited to its owner's callsign, yours allowed. M17 has no
codeplug channels yet: it runs in the VFO only.

## Using M17

1. **Settings > M17 / D-STAR / YSF**: your callsign (shared by the three modes) (empty uses the radio name), the destination (empty is `@ALL`; a reflector
   module such as `M17-XXX A`, or `ECHO` for a hotspot's echo), TX CAN and RX CAN.
2. Go to the VFO (**OK**, **4** Zones, first row **VFO**), type the frequency, then **\*** (quick settings) **> Mode**
   until it shows **M17**. M17 runs in the VFO only: the codeplug has no M17 channels yet.
3. Press **PTT** and talk. Received calls show the caller's callsign.

What works: voice TX and RX, source and destination callsigns, CAN, settings kept across power cycles, mic AGC
(Settings > Mic AGC), pre-emphasis. Codec 2 3200 is a low-rate codec and can sound slightly synthetic. Packet mode,
Codec 2 1600 and encryption are not handled (an encrypted call is not played). Details: [docs/spec/m17.md](docs/spec/m17.md).

## Using dPMR

**P25 and NXDN through a hotspot: the frequency.** DMR, YSF, D-STAR and M17 forgive a radio a few hundred hertz off a
hotspot's frequency; P25 and NXDN on MMDVM hotspots with an ADF7021 don't: the BER climbs to 3-5 % and calls drop.
Our DM-32UV was 200 Hz above two hotspots. Either fix works:

- On the radio: **Settings > Advanced > Freq trim**, in 0.1 ppm steps (0.1 ppm is 44 Hz at 440 MHz). Ours needed -0.7 ppm.
- On the hotspot (Pi-Star: Configuration > Expert > MMDVMHost, `[Modem]`): `P25RXOffset` and `NXDNRXOffset`, in Hz.
  The two we tried wanted +100 to +450 for P25 and -150 to +150 for NXDN, depending on the radio.

Try P25 to a parrot and step the trim until the hotspot's BER is lowest (under 1 %).

dPMR (Mode 1 voice) runs on the NXDN engine.

- **In the VFO**: **\*** (quick settings) **> Mode** steps FM, DMR, P25, NXDN, **dPMR**, M17, D-STAR, YSF. The VFO stays in dPMR
  after a power cycle. Home shows "dPMR CC n" (the channel code) and the ID that PTT calls.
- **On a channel**: make it NXDN, then press **OK** on **Rate** until it says **dPMR** (9600, 4800, dPMR), and save.

IDs are the 7-digit dPMR numbers; receive picks up a call already under way (late entry). Details:
[docs/user/07-channels-zones-vfo.md](docs/user/07-channels-zones-vfo.md#dpmr), [docs/spec/dpmr.md](docs/spec/dpmr.md).

## Using D-STAR

1. Your callsign is the M17 one (**Settings > M17 / D-STAR / YSF**, shared by the three modes), or the radio name when that is empty: letters and digits only. Without one, PTT is refused and the screen says where to set it.
2. **VFO**: **\*** (quick settings) **> Mode** until it shows **D-STAR**. PTT calls CQCQCQ through your own hotspot
   (your callsign, module B); other radios in simplex hear it too.
3. **Another hotspot or a repeater**: in the [codeplug editor](https://pyopower.github.io/M17Forge/codeplug/) make a D-STAR
   channel with **RPT1** the hotspot's callsign and module (`N0CALL B`) and **RPT2** its gateway (`N0CALL G`).
   **URCALL** empty calls CQCQCQ; `E` asks the hotspot for an echo.

Received calls show the caller's callsign. Transmit tried on air through an MMDVM hotspot; receive not yet. Details:
[docs/spec/dstar.md](docs/spec/dstar.md).

## Using YSF

1. Your callsign is the same one (**Settings > M17 / D-STAR / YSF**), or the radio name when that is empty. A YSF
   identity in the codeplug editor (Source call sign) takes its place.
2. **VFO**: **\*** (quick settings) **> Mode** until it shows **YSF**. PTT sends DN to ALL, DG-ID 0, wide deviation.
3. **Channels**: on the radio, a channel's **Mode** row steps to **YSF**, with **DG-ID** and **Data type** (DN,
   V/D-1 or VW, wide or narrow) rows. The [codeplug editor](https://pyopower.github.io/M17Forge/codeplug/) also sets the
   destination and separate RX and TX DG-IDs.
4. **WIRES-X**: in YSF, **\*** (quick settings) **> 3 WIRES-X**: Find node, Connect to room (5 digits), Disconnect.
   The node's answer shows on the same page.

DN, V/D-1 and VW (Voice FR) calls play. VW uses the P25 vocoder, so the hamdv images, which leave P25 out, show VW calls
without playing them. VW was tried on air both ways between an MD-UV380 and an MMDVM hotspot, not with a Yaesu radio.
Voice transmit and WIRES-X tried on air through an MMDVM hotspot; receive not yet. Details: [docs/spec/ysf.md](docs/spec/ysf.md).

## Using TETRA (DM-32UV)

The radio listens to unencrypted TETRA: networks (TMO) and radios talking directly (DMO). **It only receives**: PTT says
"TETRA: receive only". The radios with an STM32 (MD-UV380, DM-1701, MD-9600, MD-380) can't do it: their receiver hands
the processor a band too narrow for TETRA.

<p>
<img src="docs/ux/screens/240x320i10x5/tetra_call.png" width="180" alt="A group call on a TETRA network">
<img src="docs/ux/screens/240x320i10x5/tetra_search_menu.png" width="180" alt="The networks found">
<img src="docs/ux/screens/240x320i10x5/tetra_direct_call.png" width="180" alt="A direct mode call">
<img src="docs/ux/screens/240x320i10x5/tetra_memories.png" width="180" alt="TETRA memories">
</p>

<sub>Rendered by the UI simulator, with made-up networks and numbers.</sub>

1. **The voice needs one more file.** The speech tables are ETSI's and can't come with the firmware. Before it
   installs, the [web installer](https://pyopower.github.io/M17Forge/flash/) links to ETSI's free archive
   (`en_30039502v010303p0.zip`) and copies the tables into your image, on your own computer. Without them the radio shows
   the calls but plays no sound. The filled image is for your own radio: don't pass it on.
2. **Open it**: **Tools > TETRA**, or in the VFO **\*** (quick settings) **> Mode** to **TETRA** (after the last mode) and
   **Back**. From the VFO it goes to the last cell heard;
   **OK > Search > From the VFO** changes that to the VFO's frequency.
3. **Networks**: it looks for one by itself (the cells used before, then the band) and roams as the cell says.
   **OK > Search** has the band, the list of networks found and automatic search on or off. Digits go to a frequency.
4. **Direct mode**: **OK > Mode**, then **Scan** goes round your memories or the band and stops on a call.
5. **Memories**: 16, with a name: **OK > Memories**, OK saves what is on into an empty one or goes to a stored one, **#**
   renames or deletes.
6. **Groups**: every group is heard until you mark some and set **Hear** to **Marked**. The groups heard are remembered.

Encrypted calls are shown, never played: there is no decryption. The volume knob works, but the radio can't read it, so it
shows no level. Listening to networks that aren't yours may be restricted where you live: check before you do. Details:
[docs/user/24-tetra.md](docs/user/24-tetra.md), [docs/spec/tetra.md](docs/spec/tetra.md). How to widen this radio's
receive path was learned from lyra XE1POC's TETRA build.

## Using POCSAG

1. **Make a channel**: in the channel editor press **OK** on **Mode** until it says **POCSAG**, set the RX frequency
   and the **RIC** (the pager address, up to 2097151; empty is **All**: every page heard). Save.
2. **Receive**: pages for the RIC (or every page) arrive in **Messages**; the sender shown is the RIC.
3. **Send**: clear **RX only** on the channel, then write a message as for DMR, to the pager's RIC. PTT alone sends
   nothing; pages go out simplex on the RX frequency.

Not tried on air yet: reports welcome. Details: [docs/spec/pocsag.md](docs/spec/pocsag.md),
[docs/user/07-channels-zones-vfo.md](docs/user/07-channels-zones-vfo.md#pocsag).

## Using the OOK remote

**Tools > OOK remote**: 16 named memories, each a fixed-code 433 MHz remote (EV1527, PT2262 or a plain 1-32 bit binary
code) on one of the remote frequencies the radio can transmit on (418.000, 433.420, 433.920, 433.930 MHz). Press **OK**
on a memory to arm it, then hold **PTT** to send it: the radio uses its lowest power and stops after 10 seconds.
Rolling-code remotes (most cars, modern garage doors) can't be copied. Short-range devices have power and duty-cycle
limits that depend on the country; even the lowest power can be above them. Guide:
[docs/user/18-ook-remote.md](docs/user/18-ook-remote.md).

**Changed from RadioFoundry** to make room for M17 beside the satellite passes: the USB network adapter and the DMR IP
gateway are off on the radios above. Everything else follows RadioFoundry and its manual, merged in regularly.

## Licenses and reports

**M17Forge as a whole is GPL-3.0-or-later** ([COPYING](COPYING)), since v26.12.5: that lets it carry GPL code such
as other projects' digital modes. Each file keeps the license its SPDX line names: RadioFoundry's files stay MIT
([LICENSE](LICENSE), copyright The RadioFoundry Authors), and so do the files M17Forge wrote before the change; new
GPL files say so in their header. Codec 2 ([third_party/codec2](third_party/codec2)) is LGPL 2.1
([LICENSES/LGPL-2.1-only.txt](LICENSES/LGPL-2.1-only.txt)): its source, with our changes, is in that submodule, so you
can rebuild and relink the firmware with your own copy. RadioFoundry's clean-room rule ([docs/CLEANROOM.md](docs/CLEANROOM.md))
does not bind M17Forge: GPL code may come in with every notice and its authors' credit kept. Images never contain the AMBE codec: the installer keeps the
one already in your radio.

Questions, help and news: M17Forge's [Telegram group](https://t.me/+LKcCbWGRnoU4ODg0). Report M17Forge problems
[here](https://github.com/pyopower/M17Forge/issues), not to RadioFoundry. The text below is
RadioFoundry's own README: its links to radiofoundry.org install RadioFoundry, without M17.

---

# RadioFoundry

**English** · [简体中文](README.zh.md)

**Free, MIT-licensed multi-mode firmware for affordable digital radios: DMR, P25, NXDN and FM.** One shared core runs the digital voice stacks, the UI, the codeplug and
the host tools; each radio adds a thin board layer. It brings the features low-cost stock firmware leaves
out, with a UI designed from first principles. Anyone can use it for anything, commercial products included.

### 🌐 [radiofoundry.org](https://radiofoundry.org)

**The website is the recommended way to install RadioFoundry and to edit your radio's codeplug.** In a Chromium browser
(Chrome, Edge), plug in the radio and use the [web installer](https://radiofoundry.org/flash/index.html) to back up,
install, update and restore, and the [Codeplug Editor](https://radiofoundry.org/codeplug/index.html) for channels, zones,
contacts and the DMR ID database. Nothing to install, and your files never leave your computer. The command line tools
and the [manual steps](docs/user/02-installing.md) are for scripting and for browsers that can't talk to a radio.

**[Install](docs/user/02-installing.md)** · **[User manual](docs/user/README.md)** · **[Radios](#radios-and-status)** ·
**[Features](#features)** · **[Developer docs](docs/dev/README.md)**

<p>
<img src="docs/ux/screens/240x320i10x5/boot.png" width="200" alt="Boot screen">
<img src="docs/ux/screens/240x320i10x5/home_dual_two_rx.png" width="200" alt="Dual watch with both channels receiving">
<img src="docs/ux/screens/240x320i10x5/tools.png" width="200" alt="Tools: scan, position, hotspot, USB network, repeater, roaming, APRS">
<img src="docs/ux/screens/240x320i10x5/zone_offer.png" width="200" alt="A zone shared by another radio, offered for import">
</p>
<p>
<img src="docs/ux/screens/160x120i5/rx_group.png" width="200" alt="A group call with the caller's name and location">
<img src="docs/ux/screens/160x120i5/message_view.png" width="200" alt="A text message with quick replies">
<img src="docs/ux/screens/160x120i5/zone_offer_preview.png" width="200" alt="Previewing a shared zone's channels">
<img src="docs/ux/screens/160x120i5/emergency.png" width="200" alt="An emergency call">
</p>
<p>
<img src="docs/ux/screens/128x64/home_fm.png" width="200" alt="Home screen on an FM channel">
<img src="docs/ux/screens/128x64/tx.png" width="200" alt="Transmitting">
<img src="docs/ux/screens/128x64/contacts.png" width="200" alt="Contacts">
<img src="docs/ux/screens/128x64/zones.png" width="200" alt="Zones">
</p>

<sub>Top to bottom: DM-32UV (240x320 color), DM-1701 (160x120 color) and DM-1801 Pro (128x64 mono) screens, rendered
by the UI simulator (`make -C tests/host ui-gallery`).</sub>

## Radios and status

<!-- generated: tools/boards.py docs radios; edit boards/*/board.toml [status] and docs/spec/radios.md -->
| Radio | Builds | Host tests | On the radio | Support |
|---|:---:|:---:|:---:|---|
| [Baofeng DM-32UV](docs/testing/dm32-bringup.md) | ● | ● | ● | FM and DMR voice both ways, CTCSS/DCS, APRS both ways, GPS data, the hotspot and each split duplex half work on air. Open: FM deviation at 12.5 kHz and an outdoor GPS fix. |
| [Baofeng DM-1701](docs/spec/hardware-dm1701.md), Retevis RT84 | ● | ● | ● | FM, DMR voice and data, text messages, alerts, emergency, scan, the hotspot, single frequency repeating, each split duplex half and the USB network services work on air. Open: standalone SFR and a two-radio split duplex pair. |
| [Baofeng DM-1801 Pro](docs/testing/dm1801pro-bringup.md), DM-1801 | ● | ● | ● | FM with CTCSS/DCS, DMR voice with the radio's own codec, DMR data and text, the hotspot, single frequency repeating, the PPP network services and each split duplex half work on air. Open: VHF transmit and VOX. |
| [Radioddity DB25-D PRO](docs/spec/hardware-db25d.md), Kydera CDR-300UV (mobile) | ● | ● | ● | FM and DMR voice both ways, the hotspot, the DMR VFO, the PPP network services, cable programming and settings storage work on the radio. The older FD6818 batches run the same image, untested on a radio. Open: the Retevis RT73. |
| [TYT MD-380](docs/testing/md380-bringup.md), MD-390, Retevis RT3 | ● | ● | ● | FM with CTCSS both ways, DMR voice and SMS in simplex and through a repeater or hotspot on either slot, and codeplug and ID database programming work on a UHF radio. Open: DCS, the tone deviation and the untested VHF image. |
| [TYT MD-UV380](docs/testing/mduv380-bringup.md), MD-UV390, Retevis RT3S, MD-UV390 Plus 10 W | ● | ● | ● | Built on the UV380 family code, with the MD-UV380's keys, display, power tables and GPS. Run on radios by community testers. |
| [TYT MD-9600](docs/spec/hardware-md9600.md), Retevis RT90 (mobile) | ● | ● | ● | One image serves every board revision. On a V1-V3 radio, FM and DMR on both bands, DMR voice and data, text messages, roaming, scan, dual watch, APRS, the hotspot, each split duplex half and the USB network services work on air, with every power level checked on a wattmeter on both bands. V4A/V5 boards are detected; on older boards the radio asks for the revision once. Open: V4 boards have not run on a radio, one V4A/V5 report has DMR transmit dropping out (#750), and SFR loses inbound voice frames. |
| [Retevis RT10](docs/spec/hardware-rt10.md) | ● | ● | ● | Boots from the boot ROM with the host link, stub entry, the watchdog and the crash log. FM receive with CTCSS/DCS decode, FM transmit, DMR transmit and receive with the radio's own codec, P25 (conventional, and trunked transmit) and NXDN at 4800 bit/s on stored channels, and APRS transmit work on the radio. |
| AnyTone AT-D878UV, AT-D878UV Plus, AT-D878UVII Plus, AT-D868UV v2b (96 KB RAM) | ◐ | ◐ | ◐ | In progress ([#391](https://github.com/radiofoundry/radiofoundry/pull/391)). FM, DMR, GPS, APRS, display, keys, settings, codeplug, USB programming and beeps work on the AT-D878UV; AT-D868UV v2b is untested. Open: Bluetooth. |
| Radioddity GD-77 / GD-77S, TYT MD-760, Baofeng DM-1801 v1 / DM-860, RD-5R | ◐ | ◐ | ◐ | In progress ([#111](https://github.com/radiofoundry/radiofoundry/pull/111)). 128x64 UI, keys, power, FM receive and DMR data work. Open: transmit, codec and update path on a radio (newer DM-1801 and DR-1801 are different hardware). |
| Radioddity GD-88 | ◐ | ◐ | ◐ | In progress ([#132](https://github.com/radiofoundry/radiofoundry/pull/132)). FM, DMR voice and data, P25 and NXDN voice, dual watch on the second receiver, transmit, settings and host link work on the radio. Open: power-level wattmeter check. |
| AnyTone AT-D578UV (mobile) | ◐ | ◐ | ◐ | In progress ([#291](https://github.com/radiofoundry/radiofoundry/pull/291)). FM, DMR voice, SMS, positions, dual watch, GPS, APRS RX, P25 and NXDN voice and the flash stub work on GD32F303; beta builds exist for all variants. Open: air band AM on KTMicro ([hardware-anytone.md](docs/spec/hardware-anytone.md)). |
| TYT MD-2017 / Retevis RT82 | ◐ | ◐ | ○ | In progress ([#297](https://github.com/radiofoundry/radiofoundry/pull/297)). Builds on the UV380 family with the MD-2017's pins, keys, navigation ring and second AT1846S; second receiver rests. Open: every function on air. |
| Baofeng DM-36 | ○ | ○ | ○ | In progress ([#607](https://github.com/radiofoundry/radiofoundry/pull/607)). FM, display, keys and programming work. Open: DMR voice on air and power levels. |
| AnyTone AT-D890UV, BTECH DA-7X2 / DA-7X2 PRO, BridgeCom Maverick / Maverick Pro | ○ | ○ | ○ | In progress ([#700](https://github.com/radiofoundry/radiofoundry/pull/700)). DA-7X2 (#639) and Maverick (#871) are the same radio. |
| AnyTone AT-D168UV / AT-D168UV PRO, Radioddity GD-168 / GD-168 PRO | ○ | ○ | ○ | In progress ([#439](https://github.com/radiofoundry/radiofoundry/pull/439)). GD-168 (#743) is the same radio. |
| Radioddity DB40-D, Kydera CDR-700UV (mobile) | ○ | ○ | ○ | Planned. Hardware needed. Dual HR_C7000-class SoCs (A and B); follows the GD-88 port. |
| AnyTone AT-D868UV (64 KB RAM) | ○ | ○ | ○ | Planned. Follows the AT-D878UV port; needs a build that fits 64 KB RAM. |
| BTECH DMR-6X2 / DMR-6X2 PRO, Alinco DJ-MD5, Radioddity GD-AT10G | ○ | ○ | ○ | Planned. Follows the AT-D878UV port. |
<!-- end generated -->

● done&nbsp;&nbsp; ◐ partly, or only in the linked pull request so far&nbsp;&nbsp; ○ not yet

- **Releases** carry firmware for the supported radios (without the codec), `rfoundry` for Windows, macOS and Linux,
  and the user manual as a PDF. Nothing to build: install with the [web installer](https://radiofoundry.org/flash/index.html), or see [Installing](docs/user/02-installing.md).
- **What has been checked on the air**, per feature and per radio: [on-air coverage](docs/testing/on-air-coverage.md)
  and the [feature matrix](docs/feature-matrix.md#checked-on-each-radio). "Host-tested" means it works against
  simulated chips, not yet on air.
- **Check TX frequency** against an external reference (counter, service monitor or MMDVMCal) before relying on it:
  accuracy comes from each radio's factory calibration, and one MD-380 measured 1.9 kHz high
  ([#108](https://github.com/radiofoundry/radiofoundry/issues/108)).
- The chips in each radio and the planned port order: [docs/spec/radios.md](docs/spec/radios.md).

## Features

| Feature | What it does |
|---|---|
| **DMR voice** | Group and private calls, talker alias, basic privacy ([dmr-voice](docs/spec/dmr-voice.md)) |
| **DMR data** | Text messages, wireless zone & channel sharing, ARS, LRRP, call alert, radio check ([dmr-data](docs/spec/dmr-data.md), [zone-share](docs/spec/zone-share.md)) |
| **Emergency** | Alarm, emergency call with hot mic, alerts ([dmr-emergency](docs/spec/dmr-emergency.md)) |
| **FM** | CTCSS/DCS, roger beep, 1750 Hz burst ([radio-features](docs/spec/radio-features.md)) |
| **Dual watch, scan, VFO** | Two channels at once; zone, VFO and dual watch scan that stops for DMR calls in progress; any frequency by hand in FM or DMR ([radio-features](docs/spec/radio-features.md)) |
| **Roaming** | Moves to the strongest repeater of a zone, surveying sites during idle beacons ([dmr-roaming](docs/spec/dmr-roaming.md)) |
| **APRS** | Position, status and messages on FM, positions over DMR to an APRS gateway, KISS TNC ([aprs](docs/spec/aprs.md)) |
| **Hotspot** | The radio is an MMDVM modem over USB, including MMDVM single frequency repeating ([mmdvm-protocol](docs/spec/mmdvm-protocol.md), [sfr](docs/spec/sfr.md)) |
| **USB network** | The radio is a USB network adapter that routes IP over DMR, with a status page, rigctld, KISS over TCP, APRS-IS, mDNS, TFTP and SNMP on the link ([usb-network](docs/spec/usb-network.md), [tcp-services](docs/spec/tcp-services.md)) |
| **Split duplex repeater** | Experimental: two radios on one MMDVM host as a full duplex repeater ([split-duplex](docs/spec/split-duplex.md)) |
| **Programming** | The Codeplug Editor on the web site, or qdmr ([cps-protocol](docs/spec/cps-protocol.md)) |
| **UI** | Designed from first principles, the same on a 128x64 mono LCD or a 240x320 color panel, keypad or knob, with press budgets checked by the host tests ([principles](docs/ux/principles.md), [screens](docs/ux/screens/)) |

What each radio supports is in the [feature matrix](docs/feature-matrix.md). Every feature that costs flash has a
build switch ([build-config](docs/build-config.md)).

## Interoperability

**Across hardware.** One core runs on every radio, and never checks which radio it's on. A board file picks the chips
and describes the bands, power levels, screen and keys. Today that's two MCUs (STM32F405, C-SKY CK803S), three DMR
modems (HR_C5000, HR_C6000, HR_C7000) and four RF chips (AT1846S, BK4819, FD6818, SKY72310) under the same code.

**With the radios and software people already have.** We support the formats other radios use:

| Area | Supported now | Planned |
|---|---|---|
| Air interface | ETSI DMR Tier II: simplex, repeater, MMDVM SFR (single frequency repeater), repeater roaming | Standalone SFR (repeater and user roles on a channel); ETSI Tier III trunking |
| Text messages | ETSI IP text (the default; individual texts confirmed); Motorola TMS; ETSI short data in 7-bit, ISO 8859, UTF-8 and UTF-16; ETSI UDT text | Hytera text format |
| Location | Motorola LRRP location answers and ARS registration; ETSI GPS Info in voice calls (the caller's position shown with distance and bearing, ours sent from the APRS position); APRS position, status and messages on FM (Bell 202 AFSK) and positions over DMR to an APRS gateway ID; KISS TNC on USB | NMEA from the radio's GPS receiver, ETSI UDT location reports, APRS receive and iGate on radios that can sample received audio |
| Signaling | call alert, radio check and emergency, each in the Motorola and ETSI forms; talker alias in all four ETSI formats | DTMF and 5-tone on FM |
| Privacy and encryption | Motorola Basic Privacy, Anytone 16-bit Basic Privacy | ARC4 and AES-256 per the DMR Association interoperability profiles |
| Programming | The Codeplug Editor on the web site: every RadioFoundry radio over USB or the programming cable, CSV and qdmr YAML import and export, DMR ID database and contacts from RadioID.net. qdmr, over its open-firmware codeplug protocol | an open, published native codeplug format with its own qdmr driver |
| Hotspot and network | MMDVM modem protocol (MMDVMHost, Pi-Star, WPSD and the networks behind them); IP over DMR with the radio as a USB network adapter (confirmed data, SAP 3 compressed UDP headers, control station mode for dispatch software); HTTP status, Hamlib rigctld, KISS over TCP, APRS-IS, mDNS, TFTP and SNMPv2c on the USB link; two radios as one full duplex repeater (experimental, build switch; each half passes on air, one pair checked on the bench) | the split duplex host side (`tools/split_duplex_host.py` is a test host) |
| Audio to a computer | | USRP over UDP (AllStarLink, DVSwitch), USB sound card with serial-line PTT ([usb-audio](docs/spec/usb-audio.md)) |

"Supported now" means built and passing its tests; [Radios and status](#radios-and-status) says what is checked on air.
Every format is specified in [docs/spec](docs/spec), so other projects can implement the same thing.

## The AMBE codec

DMR voice needs DVSI's proprietary AMBE+2 vocoder. RadioFoundry never ships it, in this repository or in any binary.

Each radio runs the codec from its own stock firmware. [rfoundry](tools/rfoundry/README.md) takes it from the stock
firmware file you downloaded, on your machine, checks that file by SHA-256 and writes the codec with RadioFoundry. If the radio
already holds the right codec, it writes only RadioFoundry's own sectors. Without a codec the firmware runs FM only. Details
and supported stock files: [the codec](docs/dev/codec.md).

## Building

You need make, Python 3.11 or later, and `arm-none-eabi-gcc` (STM32F405 radios) or a `csky-elf` GCC (HR_C7000
radios).

```
tools/boards.py list        # the board ids
make BOARD=dm1701           # one board's image; there is no default board
make -C tests/host          # host tests
tools/ci.sh                 # everything a pull request must pass
```

Toolchains, make targets and each radio's flashing route: [building](docs/dev/building.md).

## Documentation

| | |
|---|---|
| [User manual](docs/user/README.md) | Installing, keys and screens, FM, DMR, messages, hotspot, settings, troubleshooting (also a PDF in each release) |
| [Developer docs](docs/dev/README.md) | Architecture, building, adding a radio, testing, the debug link, CPS, the codec, contributing, releases |
| [Specs](docs/spec/README.md), [UX](docs/ux/), [Testing](docs/testing/README.md) | Behavior, hardware and protocols; UI design; test procedures. Everything: [docs/README.md](docs/README.md) |

## How it's tested

| Level | What it does |
|---|---|
| Unit | Single pieces (error correction, encoders, the settings format) against answers from the standards or real radios |
| Software in the loop | The real firmware code, built for the host, runs whole features (calls, messages, codeplug writes) against simulated chips |
| UI simulator | Draws the real screens at every display size, walks the menus with scripted keys, and renders every screenshot here |
| Hardware in the loop | The same kind of scripts against a radio on USB over the [debug link](docs/spec/debuglink.md), with an SDR bench as the other station ([tests/hil](tests/hil/README.md)) |

`tools/ci.sh` builds every radio with each feature switch on and off, checks that every image fits, and runs the
license and clean-room checks. CI runs the host tests (also under ASan and UBSan) and every default build on each
push, and the full matrix nightly ([CI](docs/dev/ci.md), [testing](docs/dev/testing.md)).

## FAQ

**Why allow commercial use?**

Why not? Commercial use is the reason we can buy $40 DMR radios. If everything DMR were ham-only, we would still be
paying $500 for a decent radio. Nobody "loses" here, because the project authors aren't trying to make any money off
of this. If someone can figure out a way to use it in their product and make money, great! We're not in the business
of selling DMR firmware, we just want everyone to have access to a decent one.

**Why reinvent the wheel?**

RadioFoundry covers most of these radios with one core under a license that lets anyone use it, so work on one radio
helps every other.

**Why another radio firmware?**

DMR has features that cheaper radios almost never implement: data, location, emergency, roaming, IP. They are
useful in commercial service and to hams alike.

**How can I help?**

Any way you can:

- **Test and report.** Run RadioFoundry on your radio and [report what breaks](https://github.com/radiofoundry/radiofoundry/issues/new?template=bug_report.yml). If the radio restarted,
  include the crash log from **Settings > Advanced > Crash log** ([settings](docs/user/17-settings.md#crash-log)).
- **Ask.** [Request a feature](https://github.com/radiofoundry/radiofoundry/issues/new?template=feature_request.yml) or [a radio](https://github.com/radiofoundry/radiofoundry/issues/new?template=radio_request.yml) you'd like supported.
- **Contribute.** Send pull requests for code or docs ([contributing](docs/dev/contributing.md)).
- **Donate or lend a radio.** This helps the most, especially older models that are hard to find now, because every
  port needs the hardware on the bench.

**Can I use RadioFoundry in my own project?**

Yes, including commercial and closed-source products. The license has one condition: keep our copyright and
license notices in the code you copy and with the firmware you ship. We also ask that you give your project its
own name. If you're adding a feature, we'd be glad to have it here, credited to you, on every radio whose
hardware can run it: start a [discussion](https://github.com/radiofoundry/radiofoundry/discussions) or send a pull
request. Details: [using RadioFoundry in your project](FORKING.md).

**Was this project AI-generated?**

No. This project is the result of thousands of hours of combined human effort from several contributors, spent on
radio teardowns, reverse engineering, software architecture, and testing. AI was used as a pair programmer to speed up
support for additional radios and to make the project's ambitious scope possible and sustainable.

## Clean room and licensing

RadioFoundry is MIT licensed ([LICENSE](LICENSE)) and a clean-room project: code is written from prose specs, datasheets and
public standards, independent of earlier radio firmwares. No GPL code, no non-commercial code, no vendor SDKs. The
rules and checks: [docs/CLEANROOM.md](docs/CLEANROOM.md). Third-party code in `third_party/` (FreeRTOS, TinyUSB, ST's
HAL and CMSIS) keeps its own permissive license ([LICENSES/](LICENSES/)). So do the few files in the tree ported from
permissively licensed code, each under its original notice: the full-rate voice decoder's dequantizer and tables come
from mbelib (ISC). To build on RadioFoundry in
another project: [using RadioFoundry in your project](FORKING.md).

## Acknowledgements

RadioFoundry builds on years of community work that opened these radios up. None of that code is in RadioFoundry (see above), but
the reverse engineering and documentation behind it made this project possible. Thanks to:

- Travis Goodspeed KK4VCZ and the md380tools contributors, for the first open work on the MD-380 family.
- Warren Merkel KD4Z, for md380tools-vm and for support of the open DMR software development community.
- Roger Clark VK3KYY, Kai Ludwig DG4KLU, Daniel Caujolle-Bert F1RMB and the OpenGD77 contributors, for open
  firmware on the GD-77, MD-UV380, DM-1701, MD-9600 and others.
- The OpenRTX team, for their hardware documentation.
- The OpenDM32 project, for its DM-32UV research.
- Jonathan Naylor G4KLX and the MMDVM and MMDVMHost contributors, for open hotspots and repeaters.
- Cort Buffington N0MJS and the HBlink contributors, for open DMR networking.
- Hannes Matuschek DM3MAT and the qdmr contributors, for qdmr, which RadioFoundry radios work with.

And to the author of mbelib, whose ISC-licensed decoder the full-rate voice decoder's dequantizer is ported from.

## Contributing

Issues and pull requests are welcome. Read [docs/CLEANROOM.md](docs/CLEANROOM.md) first, keep radio-specific code out
of `core/`, put anything that costs flash behind a `CONFIG_` switch, and make sure `tools/ci.sh` passes. Details:
[contributing](docs/dev/contributing.md). Building something on RadioFoundry in your own project? Read
[FORKING.md](FORKING.md): what the license asks, and why we'd rather have your feature here.

## Layout

| Path | What |
|---|---|
| `core/` | Radio-independent code: DMR stack (`core/dmr`), radio state machine (`core/radio`), UI (`core/ui`), hotspot, host link, codeplug, settings, CPS, debug link |
| `hal/` | Interfaces the core uses (modem, RF, audio, codec, flash, display, input), and the `board_t` descriptor |
| `drivers/` | Chip drivers shared across radios |
| `platform/` | Per-SoC startup, clocks, interrupts and RTOS glue (`stm32f4`, `hrc7000`) |
| `boards/` | One directory per radio: board descriptor, pins, feature defaults, linker script, codec hosting |
| `boot/` | First stages in front of the application, for radios whose loader starts it directly (`boot/db25d`) |
| `config/` | Build-time feature switches |
| `third_party/` | Permissively licensed upstream code, as submodules (FreeRTOS, ST HAL and CMSIS, TinyUSB) |
| `tools/` | Flashing (`rfoundry`), release packaging, codec merge, CPS client, debug link client (`rfoundry_debug.py`), CI, SDR bench tools |
| `tests/host/` | Unit and SIL tests, the UI simulator (`tests/host/sim`) |
| `tests/hil/` | HIL tests: pytest against a radio and the SDR bench |
| `docs/spec/` | Behavior, hardware facts and protocols; `gotchas.md` lists past bugs by subsystem |
| `docs/ux/` | UI principles, flows, the screenshot gallery |
| `docs/user/`, `docs/dev/`, `docs/testing/` | User manual (built to PDF on release tags), developer documentation, test procedures |
