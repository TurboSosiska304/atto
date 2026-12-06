/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.section .text
.global enter_user_mode
.type enter_user_mode, @function
enter_user_mode:
    movq %rdi, %rcx
    movq %rsi, %rdx
    movw $0x1b, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    pushq $0x1b
    pushq %rdx
    pushq $0x202
    pushq $0x23
    pushq %rcx
    iretq
.size enter_user_mode, . - enter_user_mode

.section .note.GNU-stack,"",@progbits
