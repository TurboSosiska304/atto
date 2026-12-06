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
}

SECTIONS
{
  . = 0xffffffff80000000;
  __kernel_start = .;

  .limine_requests : {
    KEEP(*(.limine_requests_start_marker))
    KEEP(*(.limine_requests))
    KEEP(*(.limine_requests_end_marker))
  } :limine_requests

  . = ALIGN(4096);
  .text : {
    *(.text .text.*)
  } :text

  . = ALIGN(4096);
  .rodata : {
    *(.rodata .rodata.*)
  } :rodata

  . = ALIGN(4096);
  .data : {
    *(.data .data.*)
  } :data

  . = ALIGN(4096);
  .bss : {
    *(.bss .bss.*)
    *(COMMON)
  } :data

  . = ALIGN(4096);
  __kernel_end = .;

  /DISCARD/ : {
    *(.comment)
    *(.eh_frame)
    *(.note.GNU-stack)
  }
}
