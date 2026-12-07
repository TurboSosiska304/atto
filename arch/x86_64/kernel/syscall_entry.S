/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.section .text
.global syscall_entry
.type syscall_entry, @function
syscall_entry:
    /* cpu_local.kernel_stack is offset 0, user_rsp is offset 8. */
    movq %rsp, %gs:8
    movq %gs:0, %rsp
    pushq %r15
    pushq %r14
    pushq %r13
    pushq %r12
    pushq %rbp
    pushq %rbx
    pushq %r11
    pushq %rcx
    pushq %gs:8
    pushq %r9
    pushq %r8
    pushq %r10
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rax
    movq %rsp, %rdi
    call syscall_dispatch
    movq 80(%rsp), %rbx
    movq 88(%rsp), %rbp
    movq 96(%rsp), %r12
    movq 104(%rsp), %r13
    movq 112(%rsp), %r14
    movq 120(%rsp), %r15
    movq 8(%rsp), %rdi
    movq 16(%rsp), %rsi
    movq 24(%rsp), %rdx
    movq 40(%rsp), %r8
    movq 48(%rsp), %r9
    movq 32(%rsp), %r10
    movq 0(%rsp), %rax
    movq 72(%rsp), %r11
    movq 64(%rsp), %rcx
    movq 56(%rsp), %rsp
    sysretq
.size syscall_entry, . - syscall_entry

.section .note.GNU-stack,"",@progbits
