@ A second invented library, which uses the first (sample_library.s) the way an engine uses its script runtime.
    .syntax unified
    .arch armv7-a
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

    @ The first library's functions, called and jumped to; an import of the system's that both have.
    function across
    push {r4, lr}
    mov r4, r0
    bl sum_to(PLT)
    mov r1, r4
    bl host_add(PLT)
    pop {r4, lr}
    b tail(PLT)
    done across

    @ The first one's function through a pointer, and the system's object both see.
    function through_pointer
    push {r4, lr}
    ldr r4, 1f
2:  add r4, pc, r4
    ldr r3, [r4]
    blx r3
    ldr r3, 3f
4:  add r3, pc, r3
    ldr r3, [r3]
    ldr r3, [r3]
    add r0, r0, r3
    pop {r4, pc}
1:  .word first_function - (2b + 8)
3:  .word object - (4b + 8)
    done through_pointer

    @ A weak symbol the first library has, and one nothing has.
    .weak fibonacci
    .weak nowhere
    function weak_symbols
    ldr r3, 1f
2:  add r3, pc, r3
    ldr r0, [r3]
    ldr r1, [r3, #4]
    cmp r0, #0
    movne r0, #1
    cmp r1, #0
    orrne r0, r0, #2
    bx lr
1:  .word weak - (2b + 8)
    done weak_symbols

    @ The first library has one of this name too.
    function is_ready
    mov r0, #77
    bx lr
    done is_ready

    function calls_unlisted
    push {r4, lr}
    bl unlisted
    pop {r4, pc}
    done calls_unlisted

    @ Nothing in either library: the system's, which only this one asks for.
    function own_import
    push {r4, lr}
    bl host_double(PLT)
    pop {r4, pc}
    done own_import

    @ The system call that makes new code visible, and another one.
    function flush
    push {r7, lr}
    movw r7, #2
    movt r7, #15
    svc #0
    pop {r7, pc}
    done flush

    function other_call
    push {r7, lr}
    mov r7, #20
    svc #0
    pop {r7, pc}
    done other_call

    @ A Thumb function only the unwind table knows, between two ARM ones it knows too.
    .type before_thumb, %function
before_thumb:
    .fnstart
    mov r0, #1
    bx lr
    .fnend
    .thumb
    .type local_thumb, %function
local_thumb:
    .fnstart
    push {r4, r5, r6, r7, lr}
    .save {r4, r5, r6, r7, lr}
    mov r7, r8
    lsls r2, r1, #6
    adds r0, r2, r3
    ldrb r3, [r0, #2]
    orrs r3, r0
    pop {r4, r5, r6, r7, pc}
    .fnend
    .arm
    .align 2
    @ Not in the table: the division routines of GCC's library are not either.
    .type unlisted, %function
unlisted:
    add r0, r0, #3
    bx lr

    .type after_thumb, %function
after_thumb:
    .fnstart
    mov r0, #2
    bx lr
    .fnend

    .section .data.rel.ro, "aw", %progbits
    .align 2
first_function:
    .word sum_to
object:
    .word host_value
weak:
    .word fibonacci
    .word nowhere
