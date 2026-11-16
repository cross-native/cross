# A call chain main, a, b, c; disp calls cb through a table, which no
# relocation of disp names; each of two files has a local helper in
# .text.helper. Every section is 32-byte aligned.
    .set noreorder
    .section .text.main,"ax",@progbits
    .align 5
    .globl main
    .type main,@function
main:
    jal a
    nop
    jal disp
    nop
    jal helper
    nop
    jr $ra
    nop
    .size main, .-main

    .section .text.a,"ax",@progbits
    .align 5
    .globl a
    .type a,@function
a:
    jal b
    nop
    jr $ra
    nop
    .size a, .-a

    .section .text.b,"ax",@progbits
    .align 5
    .globl b
    .type b,@function
b:
    jal c
    nop
    jr $ra
    nop
    .size b, .-b

    .section .text.c,"ax",@progbits
    .align 5
    .globl c
    .type c,@function
c:
    jr $ra
    nop
    .size c, .-c

    .section .text.disp,"ax",@progbits
    .align 5
    .globl disp
    .type disp,@function
disp:
    lui $t0, %hi(table)
    lw $t9, %lo(table)($t0)
    jr $t9
    nop
    .size disp, .-disp

    .section .text.cb,"ax",@progbits
    .align 5
    .globl cb
    .type cb,@function
cb:
    jr $ra
    nop
    .size cb, .-cb

    .section .text.helper,"ax",@progbits
    .align 5
    .type helper,@function
helper:
    jr $ra
    nop
    .size helper, .-helper

    .section .rodata.table,"a",@progbits
    .align 2
table:
    .word cb
