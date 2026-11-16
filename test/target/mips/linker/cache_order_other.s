# The other file's local helper.
    .set noreorder
    .section .text.helper,"ax",@progbits
    .align 5
    .type helper,@function
helper:
    jr $ra
    nop
    .size helper, .-helper

    .section .text.other,"ax",@progbits
    .align 5
    .globl other
    .type other,@function
other:
    jal helper
    nop
    jr $ra
    nop
    .size other, .-other
