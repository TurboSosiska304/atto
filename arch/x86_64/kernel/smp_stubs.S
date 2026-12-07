/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.section .text

.macro PUSH_REGS
    pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %rbp
.endm

.macro POP_REGS
    popq %rbp
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rax
.endm

.global ipi_reschedule_stub
.type ipi_reschedule_stub, @function
ipi_reschedule_stub:
    cld
    PUSH_REGS
    movq %rsp, %rbp
    andq $-16, %rsp
    call ipi_reschedule_handler
    movq %rbp, %rsp
    POP_REGS
    iretq
.size ipi_reschedule_stub, . - ipi_reschedule_stub

.global ipi_tlb_stub
.type ipi_tlb_stub, @function
ipi_tlb_stub:
    cld
    PUSH_REGS
    movq %rsp, %rbp
    andq $-16, %rsp
    call ipi_tlb_handler
    movq %rbp, %rsp
    POP_REGS
    iretq
.size ipi_tlb_stub, . - ipi_tlb_stub

.global ipi_call_stub
.type ipi_call_stub, @function
ipi_call_stub:
    cld
    PUSH_REGS
    movq %rsp, %rbp
    andq $-16, %rsp
    call ipi_call_handler_c
    movq %rbp, %rsp
    POP_REGS
    iretq
.size ipi_call_stub, . - ipi_call_stub

.section .note.GNU-stack,"",@progbits
