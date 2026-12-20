// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// A call on another stack (on_stack.h)
#include "radio/on_stack.h"

#if defined(__arm__) && defined(__thumb2__)
// fn(arg) with sp at top (8-byte aligned); the caller's stack comes back after. Interrupts use the main stack, and a
// context switch in between saves this task's registers here, the stack it runs on until fn returns
__attribute__((naked, noinline)) void on_stack(void (*fn)(void *), void *arg, void *top)
{
	__asm volatile(
		"push	{r4, lr}\n"
		"mov	r4, sp\n"
		"mov	sp, r2\n"
		"mov	r3, r0\n"
		"mov	r0, r1\n"
		"blx	r3\n"
		"mov	sp, r4\n"
		"pop	{r4, pc}\n");
}
#elif defined(__csky__)
// The same on C-SKY (abiv2: arguments in r0-r3, r4-r11 callee-saved, r14 sp, r15 the link register). Interrupts run on
// a stack of their own (platform/hrc7000/freertos/portasm.S)
__asm__(
	"	.text\n"
	"	.align	2\n"
	"	.global	on_stack\n"
	"	.type	on_stack, @function\n"
	"on_stack:\n"
	"	subi	sp, 8\n"
	"	st.w	r4, (sp, 0)\n"
	"	st.w	r15, (sp, 4)\n"
	"	mov	r4, sp\n"
	"	mov	sp, r2\n"
	"	mov	r3, r0\n"
	"	mov	r0, r1\n"
	"	jsr	r3\n"
	"	mov	sp, r4\n"
	"	ld.w	r15, (sp, 4)\n"
	"	ld.w	r4, (sp, 0)\n"
	"	addi	sp, 8\n"
	"	rts\n"
	"	.size	on_stack, . - on_stack\n");
#endif
