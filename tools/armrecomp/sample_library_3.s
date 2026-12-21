@ A third invented library, built the way an ahead-of-time compiler writes one: its functions as bytes, its tables
@ among them in the code, a pointer to a table, and a trap word after which data follows. Its static symbols are kept.
    .syntax unified
    .arch armv7-a
    .arm
    .text

    @ mov r0, #7; bx lr, written as bytes: the assembler marks them as data, the sized symbol makes them code.
    .globl from_bytes
    .type from_bytes, %function
from_bytes:
    .byte 0x07,0x00,0xA0,0xE3,0x1E,0xFF,0x2F,0xE1
    .size from_bytes, . - from_bytes

    @ mov r0, #5; bx lr: a stub nothing calls by name, whose address is found at run time from the one before.
    .type stub, %function
stub:
    .byte 0x05,0x00,0xA0,0xE3,0x1E,0xFF,0x2F,0xE1
    .size stub, . - stub

    @ A table, never code, though a relocated pointer leads to it.
    .globl offsets
    .type offsets, %object
offsets:
    .word 0x00087CD4, 0x0C0B0A09, 0x16141514

    @ cmp r0, #0; bxeq lr; then a trap word, and a constant after it.
    .globl trapped
    .type trapped, %function
trapped:
    cmp r0, #0
    @ A symbol of data, by its type, at an address in the code, as a table's end can be.
    .globl inside
    .type inside, %object
inside:
    bxeq lr
    .word 0xE6000010
    .word 0x00087AF4
    .size trapped, . - trapped

    @ A runtime's stub: its argument follows the call, which the callee reads through lr before it goes on to where
    @ the stub's caller returns.
    .globl with_argument
    .type with_argument, %function
with_argument:
    blx r1
    .word 0x00087AF4
    .size with_argument, . - with_argument

    @ A subroutine inside its caller's symbol, as a finally block is: it reads the caller's frame in r11, and returns
    @ through a register other than lr.
    .globl with_finally
    .type with_finally, %function
with_finally:
    push {r11, lr}
    sub sp, sp, #8
    mov r11, sp
    str r0, [r11]
    bl 1f
    mov r0, r1
    add sp, sp, #8
    pop {r11, pc}
1:
    str lr, [r11, #4]
    ldr r1, [r11]
    add r1, r1, #1
    ldr ip, [r11, #4]
    mov pc, ip
    .size with_finally, . - with_finally

    .data
    .globl table_pointer
table_pointer:
    .word offsets
