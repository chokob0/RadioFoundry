# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# DM-1701 feature defaults (config/features.mk lists them all). 720 KB for code and read-only data: flash sectors 3-9,
# 0x0800C000 to 0x080BFFFF; the codec runs in place in sectors 10 and 11, which the app never links into
# (boards/dm1701/memory.ld, docs/spec/codec-dm1701.md). docs/feature-matrix.md has the image's size
# 160x120 display. The fault trace, the large font and LTO follow the platform (platform/stm32f4/config.mk)
# Safe area: the lens hides about 5 px left and right (bench, 2026-10-09). Top and bottom are 0: the 5 px there were
# dead space on the radio (owner, 2026-10-11). Left and right stay 5 until checked on the radio the same way
CONFIG_DISPLAY_INSET ?= 5
CONFIG_DISPLAY_INSET_TOP ?= 0
CONFIG_DISPLAY_INSET_BOTTOM ?= 0
# APRS receive takes the HR_C6000's FM receive audio from the I2S stream (docs/spec/aprs.md 5.3). The iGate (RF to
# APRS-IS through tools/aprs_gate.py, 1.9 KB) is off by default
CONFIG_APRS_IGATE ?= n
# M17Forge: M17 voice (Codec 2 in software) on by default, NOT YET TRIED ON THIS RADIO
# (built and stack-checked only). Its room: the USB network
# adapter and the DMR IP gateway that needs it are off (with them the RAM runs short)
CONFIG_M17 ?= y
# M17Forge: POCSAG paging channels (docs/spec/pocsag.md): pages to the message inbox, messages sent as pages. The
# engine borrows the DMR vocoder's memory while it runs. NOT YET TRIED ON AIR (host tests only)
CONFIG_POCSAG ?= y
# M17Forge: D-STAR DV voice (docs/spec/dstar.md): the VFO's mode tile and D-STAR channels. Runs in P25's idle memory,
# as M17. NOT YET TRIED ON AIR (host tests only)
CONFIG_DSTAR ?= y
# M17Forge: YSF voice (docs/spec/ysf.md): DN and V/D mode 1 through the DMR vocoder, the VFO's mode tile and YSF
# channels. Runs in P25's idle memory. NOT YET TRIED ON AIR (host tests only)
CONFIG_YSF ?= y
# M17Forge: OOK remote controls (Tools > OOK remote): the board family's TX supply pin keys the carrier
# (PIN_PA_EN1, radio_uvf.c). NOT YET TRIED ON THIS RADIO (built only)
CONFIG_OOK ?= y
CONFIG_DMR_IP_GATEWAY ?= n
CONFIG_USB_NETWORK ?= n
MAXIMAL_VARS := LTO=1
# Left out of tools/ci.sh's maximal configuration: PPP stands in for the USB network adapter on UART-only radios
# (docs/spec/ppp.md), and this one has the adapter; the APRS iGate is off by default (above); French, off by
# default, so that the maximal build keeps satellite tracking and still fits the app region; Chinese stays out too
# (its glyph table does not fit beside the rest)
# OOK stays out of the maximal build (with it that build overflows the flash). Italian (off by default, about 20 KB)
# goes too, for the room the dPMR VFO mode took
MAXIMAL_SKIP := NET_PPP APRS_IGATE LANG_FR LANG_IT LANG_DEFAULT_IT LANG_ZH LANG_DEFAULT_ZH OOK DSTAR YSF

# What the radio's hardware can't do, one switch per line with the reason (tools/boards.py checks there is one;
# docs/build-config.md, "Unsupported, not written, unconfirmed"): ci's maximal configuration leaves these off
BOARD_UNSUPPORTED += FONT_XL	# the 160x120 panel is too small for the large font (it is for 240 px and wider)
BOARD_UNSUPPORTED += FONT_BIG	# the 9x18 font is drawn only on panels 220 px and wider; this one is 160x120
CONFIG_AM_RX ?= n
BOARD_UNSUPPORTED += AM_RX	# no air band receiver: the AT1846S is FM only (docs/spec/airband-and-broadcast.md)
CONFIG_BCAST_FM ?= n
BOARD_UNSUPPORTED += BCAST_FM	# no broadcast receiver (docs/spec/airband-and-broadcast.md)
BOARD_UNSUPPORTED += NAND_STORAGE	# the data flash is a 16 MB SPI NOR (docs/spec/hardware-dm1701.md, the overview)
BOARD_UNSUPPORTED += VIBRATE	# no vibration motor (docs/user/23-radios.md, What the DM-1701 lacks)
BOARD_UNSUPPORTED += FAULT_TRACE	# needs a host UART: the host port is USB, and the one UART is the GPS line
# GPS stays on: no module from the factory, but owners fit one on PA10 / PA9 (hardware-dm1701.md 14.2). Detected at run
# time in the background: a radio without one stops listening after 5 s of silence

# Chinese (CONFIG_LANG_ZH, docs/build-config.md): a line of it needs 16 px, and this class draws its words in the 6x12
# font, so core/ui/ui_screens.c moves lists, labels, the strip, the hints and the text pages up to the 8x16 font while a
# wide language is in use; Home then has no room for the zone line and a list shows 5 rows instead of 7 on the 160x120
# panel (docs/spec/ui.md 2.5). Off by default like on every radio. Its glyph table (about 27 KB, docs/feature-matrix.md)
# is far smaller than the old GB2312 one: the `chinese` CI extra builds it beside the default build
#
#	make BOARD=dm1701 CONFIG_LANG_ZH=y CONFIG_LANG_DEFAULT_ZH=y
#
# board.toml's "chinese" ci extra builds exactly that. The web flasher offers Chinese to a browser that asks for it
# (docs/user/02-installing.md); the build fits without dropping Spanish (docs/user/23-radios.md)
# Satellite tracking (about 28 KB): in the release profiles only, the full image's flash goes to the voice modes
CONFIG_SATELLITE_TLE ?= $(if $(VARIANT),$(if $(filter n,$(CONFIG_DEBUGLINK)),n,y),n)
# RF panorama and SSTV (Tools): in the release profiles only. The full image has no room left for it (about 1 KB
# short); a profile leaves out modes and has
CONFIG_PANORAMA ?= $(if $(VARIANT),y,n)
# SSTV's picture needs a 16 KB block of RAM the hamdv profile has no room for
CONFIG_SSTV ?= $(if $(filter scanner,$(VARIANT)),$(CONFIG_APRS_RX),n)
