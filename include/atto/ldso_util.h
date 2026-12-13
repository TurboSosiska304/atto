/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define ATTO_R_X86_64_NONE 0
#define ATTO_R_X86_64_64 1
#define ATTO_R_X86_64_GLOB_DAT 6
#define ATTO_R_X86_64_JUMP_SLOT 7
#define ATTO_R_X86_64_RELATIVE 8

struct atto_elf64_ehdr {
  unsigned char e_ident[16];
  uint16_t e_type;
  uint16_t e_machine;
  uint32_t e_version;
  uint64_t e_entry;
  uint64_t e_phoff;
  uint64_t e_shoff;
  uint32_t e_flags;
  uint16_t e_ehsize;
  uint16_t e_phentsize;
  uint16_t e_phnum;
  uint16_t e_shentsize;
  uint16_t e_shnum;
  uint16_t e_shstrndx;
};

struct atto_elf64_phdr {
  uint32_t p_type;
  uint32_t p_flags;
  uint64_t p_offset;
  uint64_t p_vaddr;
  uint64_t p_paddr;
  uint64_t p_filesz;
  uint64_t p_memsz;
  uint64_t p_align;
};

struct atto_elf64_sym {
  uint32_t st_name;
  unsigned char st_info;
  unsigned char st_other;
  uint16_t st_shndx;
  uint64_t st_value;
  uint64_t st_size;
};

int atto_elf_validate_ehdr(const struct atto_elf64_ehdr *eh, size_t image_size);
int atto_elf_reloc_apply(uint32_t type, uint64_t *where, uint64_t load_bias,
                         uint64_t sym_value, int64_t addend);
const struct atto_elf64_sym *
atto_elf_lookup(const struct atto_elf64_sym *symtab, size_t sym_count,
                const char *strtab, size_t strsz, const char *name,
                int *weak_undefined);
size_t atto_elf_collect_needed(const uint64_t *dyn_tags,
                               const uint64_t *dyn_vals, size_t dyn_count,
                               const char *strtab, size_t strsz,
                               const char **out, size_t out_cap);
size_t atto_ldso_build_auxv(uint64_t *out, size_t cap, uint64_t phdr,
                            uint64_t phent, uint64_t phnum, uint64_t entry,
                            uint64_t base, uint64_t pagesz);
