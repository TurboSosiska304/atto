/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.section .bss
.align 16
stack_bottom:
    .skip 16384
stack_top:

.section .text
.global _start
.type _start, @function
_start:
    cli
    leaq stack_top(%rip), %rsp
    xorq %rbp, %rbp
    call limine_main

1:
    cli
    hlt
    jmp 1b
.size _start, . - _start

.section .note.GNU-stack,"",@progbits
