# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# MD-UV380 feature defaults (config/features.mk lists them all). 720 KB for code and read-only data: flash sectors 3-9;
# the codec sectors 10 and 11 are never linked into (boards/mduv380/memory.ld, docs/spec/codec-placement.md).
# 160x128 display, every row visible. The fault trace, the large font and LTO follow the platform
# (platform/stm32f4/config.mk)
# Safe area: the TYT housing's edge crowds the top row and the two left columns; unconfirmed on this radio
# (hardware-mduv380.md 4)
CONFIG_DISPLAY_INSET ?= 0
CONFIG_DISPLAY_INSET_TOP ?= 1
CONFIG_DISPLAY_INSET_LEFT ?= 2
# APRS receive takes the HR_C6000's FM receive audio from the I2S stream (docs/spec/aprs.md 5.3). The iGate (RF to
# APRS-IS through tools/aprs_gate.py, 1.9 KB) is off by default
CONFIG_APRS_IGATE ?= n
# M17Forge: M17 voice (Codec 2 in software) on by default, beside the satellite passes. Its room: the USB network
# adapter and the DMR IP gateway that needs it are off (with them the RAM overflows by about 4 KB on the MD-UV380)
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
# M17Forge: OOK remote controls (Tools > OOK remote; the TX supply keys the carrier, radio_uvf.c)
CONFIG_OOK ?= y
CONFIG_DMR_IP_GATEWAY ?= n
CONFIG_USB_NETWORK ?= n
MAXIMAL_VARS := LTO=1
# Left out of tools/ci.sh's maximal configuration: PPP stands in for the USB network adapter on UART-only radios
# (docs/spec/ppp.md), and this one has the adapter; the APRS iGate is off by default (above); French, off by
# default, so that the maximal build keeps satellite tracking and still fits the app region, and Italian (off by
# default too) since that build came within 100 bytes of the region; Chinese stays out too (its glyph table does not
# fit beside the rest)
MAXIMAL_SKIP := NET_PPP APRS_IGATE LANG_FR LANG_IT LANG_DEFAULT_IT LANG_ZH LANG_DEFAULT_ZH DSTAR YSF

# What the radio's hardware can't do, one switch per line with the reason (tools/boards.py checks there is one;
# docs/build-config.md, "Unsupported, not written, unconfirmed"): ci's maximal configuration leaves these off
BOARD_UNSUPPORTED += FONT_XL	# the 160x128 panel is too small for the large font (it is for 240 px and wider)
BOARD_UNSUPPORTED += FONT_BIG	# the 9x18 font is drawn only on panels 220 px and wider; this one is 160x128
CONFIG_AM_RX ?= n
BOARD_UNSUPPORTED += AM_RX	# no air band receiver: the AT1846S is FM only (docs/spec/airband-and-broadcast.md)
CONFIG_BCAST_FM ?= n
BOARD_UNSUPPORTED += BCAST_FM	# no broadcast receiver (docs/spec/airband-and-broadcast.md)
BOARD_UNSUPPORTED += NAND_STORAGE	# the data flash is a 16 MB SPI NOR (docs/spec/hardware-mduv380.md, the overview)
BOARD_UNSUPPORTED += VIBRATE	# no vibration motor (docs/user/23-radios.md, What the MD-UV380 lacks)
BOARD_UNSUPPORTED += FAULT_TRACE	# needs a host UART: the host port is USB, and the one UART is the G models' GPS line

# Chinese (CONFIG_LANG_ZH): a 160x128 panel is the 160 px class, whose layout moves its words up to the 8x16 font while
# a wide language is in use (core/ui/ui_screens.c, docs/spec/ui.md 2.5), so a 16 px CJK glyph fits; Home then has no
# zone line and a list shows 5 rows instead of 7. Off by default like on every radio. Its glyph table (about 27 KB,
# docs/feature-matrix.md) is far smaller than the old GB2312 one: the `chinese` CI extra builds it beside the default build
# P25 AES-256 on transmit: in the release profiles only (about 1.2 KB short in the full image, which still plays such
# calls and refuses PTT on a channel set to send them)
CONFIG_P25_AES_TX ?= $(if $(VARIANT),$(if $(filter y,$(CONFIG_DMR_AES)),$(CONFIG_P25_AES),n),n)
# RF panorama and SSTV (Tools): in the release profiles only. The full image has no room left for it (about 2.2 KB
# short); a profile leaves out modes and has
CONFIG_PANORAMA ?= $(if $(VARIANT),y,n)
# SSTV's picture needs a 16 KB block of RAM the hamdv profile has no room for
CONFIG_SSTV ?= $(if $(filter scanner,$(VARIANT)),$(CONFIG_APRS_RX),n)
