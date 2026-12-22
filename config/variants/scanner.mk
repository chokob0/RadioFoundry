# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
## title: Professional and scanner
## summary: DMR, P25 (Phase 1 and 2 trunking), NXDN, dPMR, pagers and FM. Leaves out the amateur digital voice modes,
## summary: freeing memory for the rest.
##
## An M17Forge release profile (make VARIANT=scanner). Profiles only turn features off; the board's own limits still
## apply. M17 holds the largest share of RAM (Codec2), so this profile has the most room.

# M17 and its Codec2 voice: an amateur radio mode
CONFIG_M17 ?= n
# D-STAR: an amateur radio mode
CONFIG_DSTAR ?= n
# Yaesu System Fusion (YSF): an amateur radio mode
CONFIG_YSF ?= n
