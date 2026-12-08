/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.text
.globl _start
.type _start, @function
_start:
  leaq _start(%rip), %rbx
  shrq $20, %rbx
  cmpq $4, %rbx
  jne .Lbad

  movl $1, %eax
  movl $1, %edi
  leaq .Lok(%rip), %rsi
  movl $8, %edx
  syscall

  movl $60, %eax
  xorl %edi, %edi
  syscall

.Lbad:
  movl $1, %eax
  movl $1, %edi
  leaq .Lbadmsg(%rip), %rsi
  movl $9, %edx
  syscall
  movl $60, %eax
  movl $1, %edi
  syscall

.Lok:
  .ascii "PIE: OK\n"
.Lbadmsg:
  .ascii "PIE: BAD\n"
.section .note.GNU-stack,"",@progbits
