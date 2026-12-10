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
  /* Print diagnostics: base, entry, phdr, phnum, phent. */
  leaq .Lbad(%rip), %rsi
  movl $.Lbad_end - .Lbad, %edx
  call .Lwrite

  leaq .Lbase(%rip), %rsi
  movl $.Lbase_end - .Lbase, %edx
  call .Lwrite
  movq %r12, %rdi
  call .Lprint_hex

  leaq .Lentry(%rip), %rsi
  movl $.Lentry_end - .Lentry, %edx
  call .Lwrite
  movq %r13, %rdi
  call .Lprint_hex

  leaq .Lphdr(%rip), %rsi
  movl $.Lphdr_end - .Lphdr, %edx
  call .Lwrite
  movq %r14, %rdi
  call .Lprint_hex

  leaq .Lphnum(%rip), %rsi
  movl $.Lphnum_end - .Lphnum, %edx
  call .Lwrite
  movq %r15, %rdi
  call .Lprint_hex

  leaq .Lphent(%rip), %rsi
  movl $.Lphent_end - .Lphent, %edx
  call .Lwrite
  movq %r11, %rdi
  call .Lprint_hex

  leaq .Lnl(%rip), %rsi
  movl $.Lnl_end - .Lnl, %edx
  call .Lwrite

  /* Also dump first PT_LOAD vaddr/memsz if phdr looks sane. */
  testq %r14, %r14
  je .Lno_dump
  cmpq $56, %r11
  jne .Lno_dump
  testq %r15, %r15
  je .Lno_dump
  movq %r14, %r8
  movq %r15, %r9
.Ldump:
  testq %r9, %r9
  je .Lno_dump
  cmpl $1, (%r8)
  jne .Ldump_next
  leaq .Lload(%rip), %rsi
  movl $.Lload_end - .Lload, %edx
  call .Lwrite
  movq 16(%r8), %rdi
  call .Lprint_hex
  leaq .Lmemsz(%rip), %rsi
  movl $.Lmemsz_end - .Lmemsz, %edx
  call .Lwrite
  movq 40(%r8), %rdi
  call .Lprint_hex
  leaq .Lnl(%rip), %rsi
  movl $.Lnl_end - .Lnl, %edx
  call .Lwrite
.Ldump_next:
  addq $56, %r8
  decq %r9
  jmp .Ldump

.Lno_dump:
  movl $60, %eax
  movl $1, %edi
  syscall

/* write(stdout, %rsi, %edx) */
.Lwrite:
  movl $1, %eax
  movl $1, %edi
  syscall
  ret

/* print hex value in %rdi as 0x... */
.Lprint_hex:
  pushq %rbx
  subq $24, %rsp
  movq %rdi, %rax
  leaq 16(%rsp), %rcx
  movb $0, (%rcx)
.Lhex_loop:
  movq %rax, %rdx
  andl $0xf, %edx
  cmpb $10, %dl
  jb .Lhex_digit
  addb $('a' - 10), %dl
  jmp .Lhex_store
.Lhex_digit:
  addb $'0', %dl
.Lhex_store:
  decq %rcx
  movb %dl, (%rcx)
  shrq $4, %rax
  jne .Lhex_loop
  /* prefix 0x */
  decq %rcx
  movb $'x', (%rcx)
  decq %rcx
  movb $'0', (%rcx)
  leaq 16(%rsp), %rdx
  subq %rcx, %rdx
  movq %rcx, %rsi
  movl $1, %eax
  movl $1, %edi
  syscall
  addq $24, %rsp
  popq %rbx
  ret

.Lok:
  .ascii "interp: AT_BASE ok AT_ENTRY ok AT_PHDR ok\n"
.Lok_end:
.Lbad:
  .ascii "interp: FAIL"
.Lbad_end:
.Lbase:
  .ascii " base="
.Lbase_end:
.Lentry:
  .ascii " entry="
.Lentry_end:
.Lphdr:
  .ascii " phdr="
.Lphdr_end:
.Lphnum:
  .ascii " phnum="
.Lphnum_end:
.Lphent:
  .ascii " phent="
.Lphent_end:
.Lload:
  .ascii "  load vaddr="
.Lload_end:
.Lmemsz:
  .ascii " memsz="
.Lmemsz_end:
.Lnl:
  .ascii "\n"
.Lnl_end:
.section .note.GNU-stack,"",@progbits
