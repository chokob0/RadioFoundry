# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# The P25 bench tool (p25tool.c) on the host, from the firmware's own sources. tools/bench/p25tool.py runs this.
#   make -C tools/bench/p25            -> build/bench/p25tool, build/bench/p25p2gen (a Phase 2 carrier's symbols)
HERE    := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
ROOT    := $(abspath $(HERE)/../../..)
CORE    := $(ROOT)/core
OUT     ?= $(ROOT)/build/bench
CC      ?= cc
# Blanking __attribute__ also strips glibc's always_inline from its fortified printf wrappers, which then fail to
# build where the compiler turns _FORTIFY_SOURCE on by default
CFLAGS  := -std=gnu99 -O2 -Wall -Wextra -Wshadow -I$(CORE) -I$(ROOT)/hal '-D__attribute__(x)=' -U_FORTIFY_SOURCE \
           -DCONFIG_AIR=1 -DCONFIG_P25=1 -DCONFIG_P25_TRUNK=1 -DCONFIG_P25_PHASE2=1 -DCONFIG_P25_AES=1
SRC     := $(HERE)/p25tool.c $(CORE)/p25/p25_unit.c $(CORE)/p25/p25_rx.c $(CORE)/p25/p25_call.c $(CORE)/p25/p25_tsbk.c \
           $(CORE)/p25/p25_aes.c $(CORE)/crypto/aes256.c $(CORE)/air/air_framer.c $(CORE)/air/air_softmodem.c $(wildcard $(CORE)/fec/*.c)
HDRS    := $(wildcard $(CORE)/p25/*.h $(CORE)/crypto/*.h $(CORE)/air/*.h $(CORE)/fec/*.h) $(ROOT)/hal/hal_air.h $(ROOT)/hal/hal_baseband.h

P2SRC   := $(HERE)/p25p2gen.c $(CORE)/p25/p25p2_burst.c $(CORE)/p25/p25p2_scramble.c $(CORE)/p25/p25p2_mac.c \
           $(CORE)/p25/p25_aes.c $(CORE)/crypto/aes256.c $(CORE)/dmr/ambe/ambeFec.c $(wildcard $(CORE)/fec/*.c)

all: $(OUT)/p25tool $(OUT)/p25p2gen

$(OUT)/p25tool: $(SRC) $(HDRS)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ $(SRC) -lm

$(OUT)/p25p2gen: $(P2SRC) $(HDRS)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -I$(CORE)/dmr/ambe -o $@ $(P2SRC) -lm

.PHONY: all clean
clean:
	rm -f $(OUT)/p25tool $(OUT)/p25p2gen
