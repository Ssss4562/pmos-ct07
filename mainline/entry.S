// SPDX-License-Identifier: GPL-2.0-only
// Start at LK's normal address, pass embedded DT and enter Image at 0x40200000.
// Only write a breadcrumb if the v3 DRAM log header is still valid.
.text
.global _start
_start:
	mov x9, #0x43f00000
	ldr w10, [x9]
	mov w11, #0x4244
	movk w11, #0x4347, lsl #16
	cmp w10, w11
	b.ne next
	ldr w10, [x9, #40]
	cmp w10, #0x10000
	b.ne next
	ldr w10, [x9, #48]
	cmp w10, #512
	b.lo next
	cmp w10, #0xf000
	b.hi next
	add x10, x9, x10
	adr x11, message
	mov x12, #0
1:	ldrb w13, [x11, x12]
	strb w13, [x10, x12]
	add x12, x12, #1
	cmp x12, #(end - message)
	b.lo 1b
	str w12, [x9, #52]
	str w12, [x9, #56]
	dsb sy
next:
	mov x0, #0x40100000
	mov x1, xzr
	mov x2, xzr
	mov x3, xzr
	b _start + 0x180000
message:
	.ascii "CT07 LK -> ARM64 entry\n"
end:
