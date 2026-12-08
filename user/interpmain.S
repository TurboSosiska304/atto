/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.section .interp, "a"
  .asciz "/bin/interpstub"

.text
.globl _start
.type _start, @function
_start:
  /* Should not run; the PT_INTERP stub takes control. */
  movl $1, %eax
  movl $1, %edi
  leaq .Lmsg(%rip), %rsi
  movl $.Lmsg_end - .Lmsg, %edx
  syscall
  movl $60, %eax
  movl $1, %edi
  syscall

.Lmsg:
  .ascii "INTERPMAIN: BAD\n"
.Lmsg_end:

.section .note.GNU-stack,"",@progbits
