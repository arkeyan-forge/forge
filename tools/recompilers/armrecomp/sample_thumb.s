    .syntax unified
    .arch armv6k
    .text
    .arm
    .globl thumb_roundtrip
    .type thumb_roundtrip, %function
thumb_roundtrip:
    push {r4, lr}
    .word 0xfa000000 | (((thumb_body - . - 8) >> 2) & 0xffffff) | (((thumb_body - . - 8) & 2) << 23)
    pop {r4, pc}
    .size thumb_roundtrip, . - thumb_roundtrip

    .type arm_leaf, %function
arm_leaf:
    add r0, r0, #7
    bx lr
    .size arm_leaf, . - arm_leaf

    .thumb
    .hword 0xDEAD
    .thumb_func
    .type thumb_body, %function
thumb_body:
    push {r4, lr}
    movs r4, #0
1:  adds r4, #1
    subs r0, #1
    bne 1b
    movs r0, r4
2:  .hword 0xf000 | (((thumb_leaf - 2b - 4) >> 12) & 0x7ff)
    .hword 0xf800 | (((thumb_leaf - 2b - 4) >> 1) & 0x7ff)
3:  .hword 0xf000 | (((arm_leaf - 3b - 4 + ((3b - thumb_roundtrip) & 2)) >> 12) & 0x7ff)
    .hword 0xe800 | (((arm_leaf - 3b - 4 + ((3b - thumb_roundtrip) & 2)) >> 1) & 0x7fe)
    pop {r4, pc}
    .size thumb_body, . - thumb_body

    .thumb_func
    .type thumb_leaf, %function
thumb_leaf:
    ldr r1, 4f
    adds r0, r0, r1
    bx lr
    .align 2
4:  .word 13
    .size thumb_leaf, . - thumb_leaf

    .thumb_func
    .globl thumb_pointer
    .type thumb_pointer, %function
thumb_pointer:
    push {r4, lr}
    blx r1
    pop {r4, pc}
    .size thumb_pointer, . - thumb_pointer

    .thumb_func
    .globl thumb_flags
    .type thumb_flags, %function
thumb_flags:
    cmp r0, #0
    mov r1, r0
    mov ip, r0
    add ip, r0
    beq 5f
    movs r0, #22
    bx lr
5:  movs r0, #11
    bx lr
    .size thumb_flags, . - thumb_flags

    .data
    .globl thumb_address
thumb_address:
    .word thumb_leaf

    .text
    .thumb
    .thumb_func
    .globl thumb_link
    .type thumb_link, %function
thumb_link:
    mov r0, lr
    bx lr
    .size thumb_link, . - thumb_link

    .thumb_func
    .globl thumb_memory
    .type thumb_memory, %function
thumb_memory:
    push {r4, lr}
    sub sp, #8
    str r0, [sp, #4]
    ldr r4, [sp, #4]
    movs r2, #0
    str r4, [r1, r2]
    ldr r0, [r1, r2]
    strh r4, [r1, #4]
    ldrh r3, [r1, #4]
    cmp r0, r3
    bne 6f
    movs r2, #4
    ldrsb r0, [r1, r2]
    revsh r0, r0
6:  add sp, #8
    pop {r4, pc}
    .size thumb_memory, . - thumb_memory
