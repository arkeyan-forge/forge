@ An invented relocatable object, as an assembler writes one: what LoadElf lays out as a linker would
@ (arm_translate_test.cpp, TestObject). Remade with
@ clang --target=armv7a-linux-androideabi -c sample_object.s -o sample_object.o, then the object's bytes as sample_object.inc.
    .text
    .globl entry
    .type entry, %function
entry:
    push {lr}
    bl helper
    pop {pc}
    .size entry, . - entry

    .type helper, %function
helper:
    ldr r0, 1f
0:  add r0, pc, r0
    bx lr
1:  .long table - (0b + 8)
    .size helper, . - helper

    .data
    .globl table
table:
    .long entry
    .long 7

    .bss
    .globl zeroed
zeroed:
    .space 8
