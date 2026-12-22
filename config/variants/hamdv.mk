# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
## title: Amateur digital voice
## summary: DMR, M17, D-STAR, YSF, FM and pagers. Leaves out the professional and scanner modes, freeing memory for the rest.
##
## An M17Forge release profile (make VARIANT=hamdv). Profiles only turn features off; the board's own limits still
## apply. On a radio whose NXDN shares P25's memory (radio_nxdn.c NXDN_MEM_SHARED), P25 and NXDN go together, or
## NXDN takes the room back on its own.

# P25 Phase 1 and its trunking (Phase 2 with it): public safety and utility systems
CONFIG_P25 ?= n
# NXDN: business radio systems
CONFIG_NXDN ?= n
# dPMR: business radio; it runs on NXDN's engine
CONFIG_DPMR ?= n
