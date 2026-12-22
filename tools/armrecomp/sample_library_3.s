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

    @ cmp r0, #0; bxeq lr; then a trap word (bkpt), and a constant after it.
    .globl trapped
    .type trapped, %function
trapped:
    cmp r0, #0
    @ A symbol of data, by its type, at an address in the code, as a table's end can be.
    .globl inside
    .type inside, %object
inside:
    bxeq lr
    bkpt #1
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

    @ A function cut in three by symbols without a size; the middle part calls but never names sp: the callee leaves
    @ its own sp in the context.
    .globl split_frame
    .type split_frame, %function
split_frame:
    push {r4, lr}
    sub sp, sp, #8
    str r0, [sp, #4]
    .globl split_middle
    .type split_middle, %function
split_middle:
    bl deep_stack
    mov r1, r0
    .globl split_tail
    .type split_tail, %function
split_tail:
    ldr r0, [sp, #4]
    add sp, sp, #8
    pop {r4, pc}

    .globl deep_stack
    .type deep_stack, %function
deep_stack:
    push {r4, lr}
    sub sp, sp, #16
    mov r0, #7
    bl leaf_seven
    add sp, sp, #16
    pop {r4, pc}
    .size deep_stack, . - deep_stack

    .globl leaf_seven
    .type leaf_seven, %function
leaf_seven:
    mov r0, #7
    bx lr
    .size leaf_seven, . - leaf_seven

    @ A float handed over in s0 and given back in s0, as a library built for softfp still does between its own
    @ functions: float_through_vfp(bits) is bits as a float, doubled, as bits.
    .globl float_through_vfp
    .type float_through_vfp, %function
float_through_vfp:
    push {r4, lr}
    vmov s0, r0
    bl double_s0
    vmov r0, s0
    pop {r4, pc}
    .size float_through_vfp, . - float_through_vfp

    .globl double_s0
    .type double_s0, %function
double_s0:
    vadd.f32 s0, s0, s0
    bx lr
    .size double_s0, . - double_s0

    @ Points through a 4x4 matrix with NEON, as a hand-written engine loop does: transform_points(from, end, extra,
    @ matrix, to, stride) writes x, y, z of each, then the extra word.
    .globl transform_points
    .type transform_points, %function
transform_points:
    mov ip, sp
    vpush {d8-d15}
    push {r4-r6}
    vldmia r3!, {d24-d31}
    mov r6, #12
    ldr r3, [ip]
    ldr r4, [ip, #4]
    vorr q0, q15, q15
1:  vld1.32 {d6-d7}, [r0], r4
    vmla.f32 q0, q12, d6[0]
    vmul.f32 q1, q13, d6[1]
    vmul.f32 q2, q14, d7[0]
    vadd.f32 q0, q0, q1
    vld1.32 {d9}, [r2], r4
    vadd.f32 q0, q0, q2
    cmp r0, r1
    vst1.32 {d0-d1}, [r3], r6
    vorr q0, q15, q15
    vst1.32 {d9[0]}, [r3]!
    bcc 1b
    pop {r4-r6}
    vpop {d8-d15}
    bx lr
    .size transform_points, . - transform_points

    @ The same stub, its symbol ending before its argument, as Mono's trampolines are.
    .globl stub_before_argument
    .type stub_before_argument, %function
stub_before_argument:
    blx r1
    .size stub_before_argument, . - stub_before_argument
    .word 0x00087AF4

    @ The same stub in a table without sizes: its argument, which it loads, reads as an instruction, and the next
    @ stub follows. Neither may run after the call.
    .globl pooled_stub
    .type pooled_stub, %function
pooled_stub:
    ldr r2, [pc, #0]
    blx r1
    .word 0xE3A00063
    .type pooled_next, %function
pooled_next:
    mov r0, #99
    bx lr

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

    @ A handler inside its method's symbol that nothing in the method reaches: a runtime calls it from outside (Mono's
    @ filters and catch blocks), the method's frame in r11. It opens by keeping lr in that frame, 24 bytes in.
    .globl with_filter
    .type with_filter, %function
with_filter:
    push {r11, lr}
    sub sp, sp, #8
    mov r11, sp
    mov r0, #0
    add sp, sp, #8
    pop {r11, pc}
    str lr, [r11, #4]
    ldr r0, [r11]
    add r0, r0, #100
    ldr ip, [r11, #4]
    mov pc, ip
    .size with_filter, . - with_filter

    @ call_handler(frame, handler): calls a handler with a method's frame in r11, as Mono's call_filter does.
    .globl call_handler
    .type call_handler, %function
call_handler:
    push {r11, lr}
    mov r11, r0
    blx r1
    pop {r11, pc}
    .size call_handler, . - call_handler

    @ with_catch(handler): a method whose callee restores a saved context into the method's catch block, as Mono's
    @ restore_context does: every register at once, sp and pc with them. The block, 36 bytes in, reads r4 from the
    @ context and returns from the method; coming back from the callee instead gives 0.
    .globl with_catch
    .type with_catch, %function
with_catch:
    push {r4, r11, lr}
    sub sp, sp, #12
    mov r11, sp
    mov r4, #0
    mov r1, r0
    mov r0, r11
    bl restores
    mov r0, #0
    b 2f
    str lr, [r11, #8]
    add r0, r4, #41
2:
    add sp, sp, #12
    pop {r4, r11, pc}
    .size with_catch, . - with_catch

    @ restores(frame, handler): r4 = 1, r11 and sp the frame, pc the handler.
    .type restores, %function
restores:
    sub sp, sp, #64
    str r1, [sp, #60]
    str r0, [sp, #52]
    str r0, [sp, #44]
    mov r2, #1
    str r2, [sp, #16]
    mov ip, sp
    ldm ip, {r0-r15}
    .size restores, . - restores

    @ Keeps r4 across a call and puts back r5, which it changes: the context holds both at the call and after the return,
    @ where a collector reads a stopped thread's registers. ip goes along, which a runtime's trampoline reads.
    .globl keeps_registers
    .type keeps_registers, %function
keeps_registers:
    push {r4, r5, r6, lr}
    mov r4, r0
    mov r5, #0
    add ip, r0, #1
    blx r1
    mov r0, r4
    pop {r4, r5, r6, pc}
    .size keeps_registers, . - keeps_registers

    @ A function without a size, written as bytes (mov r0, #9; bx lr), which only a pointer reaches.
    .type unsized, %function
unsized:
    .byte 0x09, 0x00, 0xA0, 0xE3, 0x1E, 0xFF, 0x2F, 0xE1

    .globl after_unsized
    .type after_unsized, %object
after_unsized:
    .word 0x00087AF4

    @ libgcc's double compare that answers in the flags: a > b. The copy below sets them wrong on purpose: the
    @ translation compares on the host instead, since flags do not cross a call.
    .globl greater
    .type greater, %function
greater:
    push {r4, lr}
    bl __aeabi_cdrcmple
    movcc r0, #1
    movcs r0, #0
    pop {r4, pc}
    .size greater, . - greater
    .globl __aeabi_cdrcmple
    .type __aeabi_cdrcmple, %function
__aeabi_cdrcmple:
    cmp r0, r0
    bx lr
    .size __aeabi_cdrcmple, . - __aeabi_cdrcmple

    @ Mono's interface thunk: it puts the method's address where r2 was saved, then jumps there with "pop {r0, r1,
    @ pc}". r1 holds the method.
    .globl pop_jump
    .type pop_jump, %function
pop_jump:
    push {r0, r1, r2}
    str r1, [sp, #8]
    pop {r0, r1, pc}
    .size pop_jump, . - pop_jump

    @ Mono's switch: the table's address in the GOT, the case's address in the table, then "mov pc". The table is
    @ filled when the code is loaded: nothing in the library points at the cases (at +0x3C, +0x44, +0x48), which follow a
    @ subroutine inside the symbol, as a finally block is.
    .globl got_switch
    .type got_switch, %function
got_switch:
    cmp r0, #3
    bcs 9f
    lsl r1, r0, #2
    ldr r0, [pc]
    b 1f
    .word switch_slot - (1f + 8)
1:  ldr r0, [pc, r0]
    add r0, r0, r1
    ldr r0, [r0]
    mov pc, r0
9:  push {r4, lr}
    bl inner
    pop {r4, pc}
inner:
    mov r0, #100
    bx lr
case_0:
    mov r0, #10
    bx lr
case_1:
    mov r1, #1
case_2: @ also where case 1 goes on
    add r0, r1, #10
    bx lr
    .size got_switch, . - got_switch

    .data
switch_slot:
    .word switch_table
    .globl switch_table
switch_table:
    .space 12
    .globl unsized_pointer
unsized_pointer:
    .word unsized
    .globl table_pointer
table_pointer:
    .word offsets
