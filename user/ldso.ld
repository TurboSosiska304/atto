/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

PHDRS
{
  text PT_LOAD FILEHDR PHDRS FLAGS(5);
  rodata PT_LOAD FLAGS(4);
  data PT_LOAD FLAGS(6);
}

SECTIONS
{
  . = 0x70000000 + SIZEOF_HEADERS;

  .text : { *(.text .text.*) } :text

  . = ALIGN(4096);
  .rodata : { *(.rodata .rodata.* .rodata.str1.1 .rodata.str1.8) } :rodata

  . = ALIGN(4096);
  .data : { *(.data .data.*) } :data
  .bss : { *(.bss .bss.*) *(COMMON) } :data

  /DISCARD/ : { *(.comment) *(.eh_frame) *(.note.GNU-stack) }
}
