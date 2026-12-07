/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#define TRAMPOLINE_PHYS 0x8000
#define TRAMPOLINE_DATA (TRAMPOLINE_PHYS + 0x0f00)

.section .text
.code64

.global trampoline_start
.global trampoline_end
.global trampoline_blob_size

/*
 * The trampoline is copied to TRAMPOLINE_PHYS. The AP starts in real mode
 * at TRAMPOLINE_PHYS. Data is passed at TRAMPOLINE_DATA.
 */
.code16
.align 16
trampoline_start:
    cli
    cld
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss

    /* Load 32-bit protected mode GDT. */
    lgdtl (trampoline_gdt32_ptr - trampoline_start + TRAMPOLINE_PHYS)

    movl %cr0, %eax
    orl $0x1, %eax
    movl %eax, %cr0
    ljmpl $0x18, $(trampoline_protected - trampoline_start + TRAMPOLINE_PHYS)

.code32
trampoline_protected:
    movw $0x20, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs

    /* Enable PAE. */
    movl %cr4, %eax
    orl $(1 << 5), %eax
    movl %eax, %cr4

    /* Load CR3 from trampoline data. */
    movl (TRAMPOLINE_DATA + 0), %eax
    movl %eax, %cr3

    /* Enable long mode and NX in EFER. The AP starts with its own EFER,
     * so NXE must be set before it walks kernel page tables with NX bits. */
    movl $0xc0000080, %ecx
    rdmsr
    orl $((1 << 8) | (1 << 11)), %eax
    wrmsr

    /* Enable paging and protected mode bits. */
    movl %cr0, %eax
    orl $((1 << 31) | (1 << 0)), %eax
    movl %eax, %cr0

    lgdt (trampoline_gdt64_ptr - trampoline_start + TRAMPOLINE_PHYS)
    ljmp $0x08, $(trampoline_long - trampoline_start + TRAMPOLINE_PHYS)

.code64
trampoline_long:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs

    movq (TRAMPOLINE_DATA + 8), %rsp
    movq (TRAMPOLINE_DATA + 16), %rdi
    movq (TRAMPOLINE_DATA + 24), %rax
    xorq %rbp, %rbp
    call *%rax

1:
    hlt
    jmp 1b

.align 16
trampoline_gdt32:
    .quad 0x0000000000000000
    .quad 0x00af9a000000ffff /* 0x08 64-bit code (unused in 32-bit) */
    .quad 0x00cf92000000ffff /* 0x10 64-bit data */
    .quad 0x00cf9a000000ffff /* 0x18 32-bit code */
    .quad 0x00cf92000000ffff /* 0x20 32-bit data */
trampoline_gdt32_end:

trampoline_gdt32_ptr:
    .word (trampoline_gdt32_end - trampoline_gdt32 - 1)
    .long (trampoline_gdt32 - trampoline_start + TRAMPOLINE_PHYS)

trampoline_gdt64_ptr:
    .word (trampoline_gdt32_end - trampoline_gdt32 - 1)
    .quad (trampoline_gdt32 - trampoline_start + TRAMPOLINE_PHYS)

trampoline_end:

trampoline_blob_size:
    .quad (trampoline_end - trampoline_start)

.section .note.GNU-stack,"",@progbits
