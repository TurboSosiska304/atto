/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#define AT_NULL   0
#define AT_PHDR   3
#define AT_PHENT  4
#define AT_PHNUM  5
#define AT_BASE   7
#define AT_ENTRY  9

.text
.globl _start
.type _start, @function
_start:
  movq %rsp, %rbx

  /* Skip argc. */
  movq (%rbx), %rcx
  leaq 8(%rbx,%rcx,8), %rbx
  /* Skip argv NULL terminator. */
  addq $8, %rbx

  /* Skip envp. */
.Lskip_env:
  movq (%rbx), %rcx
  addq $8, %rbx
  testq %rcx, %rcx
  jne .Lskip_env

  xorl %r12d, %r12d /* at_base */
  xorl %r13d, %r13d /* at_entry */
  xorl %r14d, %r14d /* at_phdr */
  xorl %r15d, %r15d /* at_phnum */
  xorl %r11d, %r11d /* at_phent */

.Laux:
  movq (%rbx), %rcx
  movq 8(%rbx), %rdx
  addq $16, %rbx
  testq %rcx, %rcx
  je .Laux_done
  cmpq $AT_BASE, %rcx
  jne .Lnot_base
  movq %rdx, %r12
  jmp .Laux
.Lnot_base:
  cmpq $AT_ENTRY, %rcx
  jne .Lnot_entry
  movq %rdx, %r13
  jmp .Laux
.Lnot_entry:
  cmpq $AT_PHDR, %rcx
  jne .Lnot_phdr
  movq %rdx, %r14
  jmp .Laux
.Lnot_phdr:
  cmpq $AT_PHNUM, %rcx
  jne .Lnot_phnum
  movq %rdx, %r15
  jmp .Laux
.Lnot_phnum:
  cmpq $AT_PHENT, %rcx
  jne .Laux
  movq %rdx, %r11
  jmp .Laux

.Laux_done:
  /* Verify AT_BASE. */
  movq $0x0000007f00000000, %rax
  cmpq %rax, %r12
  jne .Lfail

  /* Verify AT_PHDR/AT_PHNUM/AT_PHENT. */
  testq %r14, %r14
  je .Lfail
  testq %r15, %r15
  je .Lfail
  cmpq $56, %r11
  jne .Lfail

  /* Verify AT_ENTRY and AT_PHDR are inside main PT_LOAD segments. */
  testq %r13, %r13
  je .Lfail

  movq %r14, %r8  /* phdr cursor */
  movq %r15, %r9  /* remaining */
  xorl %r10d, %r10d /* entry_found */
  xorl %ebp, %ebp   /* phdr_found */

.Lph:
  testq %r9, %r9
  je .Lph_done
  movl (%r8), %eax        /* p_type */
  cmpl $1, %eax           /* PT_LOAD */
  jne .Lph_next
  movq 16(%r8), %rax      /* p_vaddr */
  movq 40(%r8), %rdx      /* p_memsz */
  addq %rax, %rdx         /* end */
  cmpq %rax, %r13
  jb .Lcheck_phdr
  cmpq %rdx, %r13
  jae .Lcheck_phdr
  movl $1, %r10d
.Lcheck_phdr:
  cmpq %rax, %r14
  jb .Lph_next
  cmpq %rdx, %r14
  jae .Lph_next
  movl $1, %ebp
.Lph_next:
  addq $56, %r8
  decq %r9
  jmp .Lph

.Lph_done:
  testl %r10d, %r10d
  je .Lfail
  testl %ebp, %ebp
  je .Lfail

  /* Print success marker. */
  movl $1, %eax
  movl $1, %edi
  leaq .Lok(%rip), %rsi
  movl $.Lok_end - .Lok, %edx
  syscall

  movl $60, %eax
  xorl %edi, %edi
  syscall

.Lfail:
  movl $1, %eax
  movl $1, %edi
  leaq .Lbad(%rip), %rsi
  movl $.Lbad_end - .Lbad, %edx
  syscall
  movl $60, %eax
  movl $1, %edi
  syscall

.Lok:
  .ascii "interp: AT_BASE ok AT_ENTRY ok AT_PHDR ok\n"
.Lok_end:
.Lbad:
  .ascii "interp: FAIL\n"
.Lbad_end:
.section .note.GNU-stack,"",@progbits
