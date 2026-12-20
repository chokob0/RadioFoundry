// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// fn(arg) with the stack pointer at top (8-byte aligned), and back: for a task whose work needs a stack the RTOS heap has
// no room for, in memory its module already has. On the RTOS's stack check see RFOUNDRY_ABOVE_HEAP_SECTION (platform.mk)
#ifndef ON_STACK_H
#define ON_STACK_H

#if (defined(__arm__) && defined(__thumb2__)) || defined(__csky__)
void on_stack(void (*fn)(void *), void *arg, void *top);
#else
static inline void on_stack(void (*fn)(void *), void *arg, void *top)
{
	(void)top;
	fn(arg);
}
#endif

#endif
