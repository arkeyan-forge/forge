@ An invented Android library for arm_translate_test.cpp: what the translator meets in a real one beyond single
@ instructions. sample_library.inc holds it built (the commands are in docs/tools/toolchain/armrecomp.md).
    .syntax unified
    .arch armv7-a
    .fpu neon
    .arm
    .text

    .macro function name
    .globl \name
    .type \name, %function
\name:
    .endm
    .macro done name
    .size \name, . - \name
    .endm

    @ A loop: 1 + 2 + ... + r0.
    function sum_to
    mov r3, #0
1:  add r3, r3, r0
    subs r0, r0, #1
    bne 1b
    mov r0, r3
    bx lr
    done sum_to

    @ A switch the way GCC writes one.
    function pick
    cmp r0, #3
    addls pc, pc, r0, lsl #2
    b 9f
    b 1f
    b 2f
    b 3f
    b 1f
1:  mov r0, #10
    bx lr
2:  mov r0, #20
    bx lr
3:  mov r0, #30
    bx lr
9:  mvn r0, #0
    bx lr
    done pick

    @ Recursion, the stack, and r4 and r5 kept across the calls.
    function fibonacci
    cmp r0, #2
    bxlt lr
    push {r4, r5, lr}
    sub sp, sp, #4
    mov r4, r0
    sub r0, r0, #1
    bl fibonacci
    mov r5, r0
    sub r0, r4, #2
    bl fibonacci
    add r0, r0, r5
    add sp, sp, #4
    pop {r4, r5, pc}
    done fibonacci

    @ A tail call, and a constant from the literal pool.
    function tail
    ldr r3, 1f
    add r0, r0, r3
    b twice
1:  .word 1000
    done tail

    .type twice, %function
twice:
    lsl r0, r0, #1
    bx lr
    .size twice, . - twice

    @ An indirect call through a table the loader relocates.
    function apply
    push {r3, lr}
    ldr r3, 1f
    add r3, pc, r3
    ldr r3, [r3, r0, lsl #2]
    mov r0, r1
    blx r3
    pop {r3, pc}
1:  .word operations - (1b - 12)
    done apply

    @ A local function whose address comes from the GOT's, as GCC makes it.
    function local_pointer
    ldr r2, 1f
    ldr r3, 2f
    add r2, pc, r2
3:  add r3, r2, r3
    mov r1, r3
    bx r1
1:  .word _GLOBAL_OFFSET_TABLE_ - (3b + 4)
2:  .word hidden(GOTOFF)
    done local_pointer

hidden:
    add r0, r0, #7
    bx lr

    @ The system library: a function, and an object.
    function imported
    push {r3, lr}
    bl host_add(PLT)
    ldr r3, 1f
    ldr r2, 2f
3:  add r3, pc, r3
    ldr r3, [r3, r2]
    ldr r3, [r3]
    add r0, r0, r3
    pop {r3, pc}
1:  .word _GLOBAL_OFFSET_TABLE_ - (3b + 8)
2:  .word host_value(GOT)
    done imported

    @ A call that never returns, then data no decoder should read.
    function checked
    cmp r0, #0
    bxne lr
    push {r3, lr}
    bl abort(PLT)
    .word 0x0000009C, 0xFFFFFFFF
    done checked

    @ The same, for a function the translator cannot know never returns.
    function checked_unknown
    cmp r0, #0
    bxne lr
    push {r3, lr}
    bl host_fail(PLT)
    .word 0xFFFFFFFF
    done checked_unknown

    @ d8 and d9 belong to the caller: the call must leave them alone.
    function floats
    push {r4, lr}
    vpush {d8-d9}
    vmov s16, r0
    vmov.f32 s17, #2.0
    vmul.f32 s16, s16, s17
    mov r0, #1
    bl clobber
    vmov r0, s16
    vpop {d8-d9}
    pop {r4, pc}
    done floats

    .type clobber, %function
clobber:
    vpush {d8}
    vmov s16, r0
    vpop {d8}
    bx lr
    .size clobber, . - clobber

    @ setjmp, and longjmp back from a deeper call.
    function jumps
    push {r4, lr}
    mov r4, r0
    ldr r0, 1f
2:  add r0, pc, r0
    bl setjmp(PLT)
    cmp r0, #0
    addne r0, r0, r4
    popne {r4, pc}
    mov r4, r4
    bl throw
    mvn r0, #0
    pop {r4, pc}
1:  .word buffer - (2b + 8)
    done jumps

    .type throw, %function
throw:
    push {r4, lr}
    mov r4, #0
    ldr r0, 1f
2:  add r0, pc, r0
    mov r1, #42
    bl longjmp(PLT)
1:  .word buffer - (2b + 8)
    .size throw, . - throw

    .type initialize, %function
initialize:
    ldr r3, 1f
2:  add r3, pc, r3
    mov r2, #5
    str r2, [r3]
    bx lr
1:  .word ready - (2b + 8)
    .size initialize, . - initialize

    function is_ready
    ldr r3, 1f
2:  add r3, pc, r3
    ldr r0, [r3]
    bx lr
1:  .word ready - (2b + 8)
    done is_ready

    .section .init_array, "aw", %init_array
    .word initialize

    .section .data.rel.ro, "aw", %progbits
    .align 2
operations:
    .word twice
    .word sum_to
    .word hidden_operation

    .text
hidden_operation:
    eor r0, r0, #0xFF
    bx lr

    .bss
    .align 3
ready:
    .space 4
buffer:
    .space 256
