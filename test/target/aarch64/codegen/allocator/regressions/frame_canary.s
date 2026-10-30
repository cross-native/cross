// Checks x16 across an ABI that preserves it and needs far frame accesses.
.text
.globl frame_canary
.type frame_canary, %function
frame_canary:
    sub sp, sp, #32
    stp x29, x30, [sp, #16]
    mov x29, sp
    mov x0, #17
    mov x1, #23
    mov x2, #1
    mov x3, #2
    mov x4, #5
    str x4, [sp]
    mov x4, #7
    str x4, [sp, #8]
    mov x16, #0x1616
    bl keep_far
    mov x1, #0x1616
    cmp x16, x1
    cset x1, ne
    orr x0, x0, x1, lsl #32
    ldp x29, x30, [sp, #16]
    add sp, sp, #32
    ret
.size frame_canary, .-frame_canary
