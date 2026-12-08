/*
 * sweetgps: Linux AArch64 variadic entry points. The caller (libmnl) passes variadic
 * arguments in x0-x7 / q0-q7 and then on the stack; save them as Linux's va_start would
 * and call the C function with (named arguments..., struct lva *).
 *   struct lva { void *stack, *gr_top, *vr_top; int gr_offs, vr_offs; }
 */
.macro LVENTRY name, target, nnamed
	.globl _\name
	.p2align 2
_\name:
	stp	x29, x30, [sp, #-16]!
	mov	x29, sp
	sub	sp, sp, #224
	stp	x0, x1, [sp, #0]
	stp	x2, x3, [sp, #16]
	stp	x4, x5, [sp, #32]
	stp	x6, x7, [sp, #48]
	stp	q0, q1, [sp, #64]
	stp	q2, q3, [sp, #96]
	stp	q4, q5, [sp, #128]
	stp	q6, q7, [sp, #160]
	add	x9, x29, #16
	str	x9, [sp, #192]
	add	x9, sp, #64
	str	x9, [sp, #200]
	add	x9, sp, #192
	str	x9, [sp, #208]
	mov	w9, #(-(8 - \nnamed) * 8)
	str	w9, [sp, #216]
	mov	w9, #-128
	str	w9, [sp, #220]
	add	x\nnamed, sp, #192
	bl	\target
	mov	sp, x29
	ldp	x29, x30, [sp], #16
	ret
.endm

	.text
LVENTRY lv_printf, _l_vprintf, 1
LVENTRY lv_fprintf, _l_vfprintf, 2
LVENTRY lv_sscanf, _l_vsscanf, 2
LVENTRY lv_fscanf, _l_vfscanf, 2
