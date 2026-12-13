/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

.text
.globl _start
.type _start, @function
_start:
  xor %rbp, %rbp
  mov %rsp, %rdi
  andq $-16, %rsp
  call ldso_main
  /* ldso_main should not return. */
  mov $60, %eax
  mov $127, %edi
  syscall
1:
  hlt
  jmp 1b

.section .note.GNU-stack,"",@progbits
