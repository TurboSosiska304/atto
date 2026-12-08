/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.section .text
.global enter_user_context
.type enter_user_context, @function
enter_user_context:
    movq %rsi, %r11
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
    /* Restore FS base after loading FS selector (selector load clears it). */
    pushq %rax
    pushq %rcx
    pushq %rdx
    movl %r11d, %eax
    movq %r11, %rdx
    shrq $32, %rdx
    movl $0xc0000100, %ecx
    wrmsr
    popq %rdx
    popq %rcx
    popq %rax
    pushq $0x1b
    pushq %rdx
    pushq %r8
    pushq $0x23
    pushq %rcx
    /* Restore the caller-saved registers Linux preserves across fork/clone.
     * musl's vfork keeps its return address in %rdx across the syscall. */
    movq 120(%rdi), %r10
    movq 112(%rdi), %r9
    movq 104(%rdi), %r8
    movq 96(%rdi), %rdx
    movq 88(%rdi), %rsi
    movq 80(%rdi), %rdi
    iretq
.size enter_user_context, . - enter_user_context

.section .note.GNU-stack,"",@progbits
