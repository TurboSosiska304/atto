/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.section .text
.global _start
.type _start, @function
_start:
    movq $1, %rax
    movq $1, %rdi
    leaq message(%rip), %rsi
    movq $message_length, %rdx
    syscall

    movq $2, %rax
    xorq %rdi, %rdi
    syscall

1:
    jmp 1b
.size _start, . - _start

.section .rodata
message:
    .ascii "hello from user mode\n"
    .set message_length, . - message

.section .note.GNU-stack,"",@progbits
