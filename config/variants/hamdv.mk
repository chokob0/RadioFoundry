# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
## title: Amateur digital voice
## summary: DMR, M17, D-STAR, YSF, FM and pagers. Leaves out the professional and scanner modes, freeing memory for the rest.
##
## An M17Forge release profile (make VARIANT=hamdv). Profiles only turn features off; the board's own limits still
## apply. The air modes share one block of RAM (core/radio/radio_air_mem.h), so this profile frees mostly flash.

# P25 Phase 1 and its trunking (Phase 2 with it): public safety and utility systems
CONFIG_P25 ?= n
# NXDN: business radio systems
CONFIG_NXDN ?= n
# dPMR: business radio; it runs on NXDN's engine
CONFIG_DPMR ?= n
