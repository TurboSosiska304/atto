/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

PHDRS
{
  limine_requests PT_LOAD FLAGS(6);
  text PT_LOAD FLAGS(5);
  rodata PT_LOAD FLAGS(4);
  data PT_LOAD FLAGS(6);
  dynamic PT_DYNAMIC FLAGS(6);
}

SECTIONS
{
  . = 0x100000;
  __kernel_start = .;

  .limine_requests : {
    __limine_requests_start = .;
    KEEP(*(.limine_requests_start_marker))
    KEEP(*(.limine_requests))
    KEEP(*(.limine_requests_end_marker))
    __limine_requests_end = .;
  } :limine_requests

  . = ALIGN(4096);
  __text_start = .;
  .text : {
    *(.text .text.*)
    *(.plt .plt.*)
  } :text
  __text_end = .;

  . = ALIGN(4096);
  __rodata_start = .;
  .rodata : {
    *(.rodata .rodata.*)
  } :rodata

  .dynsym : { *(.dynsym) } :rodata
  .dynstr : { *(.dynstr) } :rodata
  .hash : { *(.hash) } :rodata
  .gnu.hash : { *(.gnu.hash) } :rodata
  .rela.dyn : { *(.rela.dyn) } :rodata
  .rela.plt : { *(.rela.plt) } :rodata
  __rodata_end = .;

  . = ALIGN(4096);
  __data_start = .;
  .data : {
    *(.data.rel.ro .data.rel.ro.*)
    *(.data .data.*)
    *(.got .got.*)
    *(.got.plt)
  } :data

  .dynamic : {
    *(.dynamic)
  } :data :dynamic

  . = ALIGN(4096);
  .bss : {
    *(.bss .bss.*)
    *(COMMON)
  } :data
  __data_end = .;

  . = ALIGN(4096);
  __kernel_end = .;

  /DISCARD/ : {
    *(.comment)
    *(.eh_frame)
    *(.note.GNU-stack)
  }
}
