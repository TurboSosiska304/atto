/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.section .text
.global syscall_entry
.type syscall_entry, @function
syscall_entry:
    movq %rsp, syscall_user_rsp(%rip)
    movq syscall_kernel_stack(%rip), %rsp
    pushq %r11
    pushq %rcx
    pushq syscall_user_rsp(%rip)
    pushq %r9
    pushq %r8
    pushq %r10
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rax
    movq %rsp, %rdi
    call syscall_dispatch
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
