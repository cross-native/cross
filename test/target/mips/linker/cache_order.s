# A loop in main calls hot_a; cold_a to cold_d never run, and vec_handler
# runs often outside the input section description that collects the rest.
# Every section is 32-byte aligned.
    .set noreorder
    .section .text.main,"ax",@progbits
    .align 5
    .globl main
    .type main,@function
main:
    li $t0, 1000
1:  jal hot_a
    nop
    addiu $t0, $t0, -1
    bnez $t0, 1b
    nop
    jr $ra
    nop
    .size main, .-main

    .section .text.hot_a,"ax",@progbits
    .align 5
    .globl hot_a
    .type hot_a,@function
hot_a:
    .space 88
    jr $ra
    nop
    .size hot_a, .-hot_a

    .section .text.cold_a,"ax",@progbits
    .align 5
    .globl cold_a
    .type cold_a,@function
cold_a:
    .space 56
    jr $ra
    nop
    .size cold_a, .-cold_a

    .section .text.cold_b,"ax",@progbits
    .align 5
    .globl cold_b
    .type cold_b,@function
cold_b:
    .space 56
    jr $ra
    nop
    .size cold_b, .-cold_b

    .section .text.cold_c,"ax",@progbits
    .align 5
    .globl cold_c
    .type cold_c,@function
cold_c:
    .space 120
    jr $ra
    nop
    .size cold_c, .-cold_c

    .section .text.cold_d,"ax",@progbits
    .align 5
    .globl cold_d
    .type cold_d,@function
cold_d:
    .space 120
    jr $ra
    nop
    .size cold_d, .-cold_d

    .section .vectors,"ax",@progbits
    .align 5
    .globl vec_handler
    .type vec_handler,@function
vec_handler:
    .space 120
    jr $ra
    nop
    .size vec_handler, .-vec_handler
