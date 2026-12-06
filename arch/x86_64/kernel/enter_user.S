/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.section .text
.global enter_user_context
.type enter_user_context, @function
enter_user_context:
    movq 0(%rdi), %rcx
    movq 8(%rdi), %rdx
    movq 16(%rdi), %r8
    movq 24(%rdi), %rax
    movq 32(%rdi), %rbx
    movq 40(%rdi), %rbp
    movq 48(%rdi), %r12
    movq 56(%rdi), %r13
    movq 64(%rdi), %r14
    movq 72(%rdi), %r15
    movw $0x1b, %r10w
    movw %r10w, %ds
    movw %r10w, %es
    movw %r10w, %fs
    movw %r10w, %gs
    pushq $0x1b
    pushq %rdx
    pushq %r8
    pushq $0x23
    pushq %rcx
    iretq
.size enter_user_context, . - enter_user_context

.section .note.GNU-stack,"",@progbits
