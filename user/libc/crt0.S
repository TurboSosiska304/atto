/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.section .text
.global _start
.type _start, @function
_start:
  xorl %ebp, %ebp
  movq (%rsp), %rdi
  leaq 8(%rsp), %rsi
  leaq 16(%rsp,%rdi,8), %rdx
  andq $-16, %rsp
  call main
  movl %eax, %edi
  movl $60, %eax
  syscall
1:
  hlt
  jmp 1b
.size _start, . - _start

.section .note.GNU-stack,"",@progbits
