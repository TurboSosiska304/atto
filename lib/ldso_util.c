/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ldso_util.h>

#define ELF_ET_EXEC 2
#define ELF_ET_DYN 3
#define ELF_EM_X86_64 62
#define ELF_PT_LOAD 1

#define AT_NULL 0
#define AT_PHDR 3
#define AT_PHENT 4
#define AT_PHNUM 5
#define AT_PAGESZ 6
#define AT_BASE 7
#define AT_ENTRY 9

static int streq(const char *a, const char *b) {
  while (*a != '\0' && *b != '\0') {
    if (*a != *b)
      return 0;
    a++;
    b++;
  }
  return *a == *b;
}

int atto_elf_validate_ehdr(const struct atto_elf64_ehdr *eh,
                           size_t image_size) {
  uint64_t ph_end;

  if (eh == NULL)
    return -1;
  if (image_size < sizeof(*eh))
    return -1;
  if (eh->e_ident[0] != 0x7f || eh->e_ident[1] != 'E' ||
      eh->e_ident[2] != 'L' || eh->e_ident[3] != 'F')
    return -1;
  if (eh->e_ident[4] != 2 || eh->e_ident[5] != 1)
    return -1;
  if ((eh->e_type != ELF_ET_EXEC && eh->e_type != ELF_ET_DYN) ||
      eh->e_machine != ELF_EM_X86_64)
    return -1;
  if (eh->e_phentsize < sizeof(struct atto_elf64_phdr) || eh->e_phnum == 0)
    return -1;
  ph_end =
      (uint64_t)eh->e_phoff + (uint64_t)eh->e_phentsize * (uint64_t)eh->e_phnum;
  if (eh->e_phoff > image_size || ph_end > image_size || ph_end < eh->e_phoff)
    return -1;
  return 0;
}

int atto_elf_reloc_apply(uint32_t type, uint64_t *where, uint64_t load_bias,
                         uint64_t sym_value, int64_t addend) {
  if (where == NULL)
    return -1;
  switch (type) {
  case ATTO_R_X86_64_NONE:
    return 0;
  case ATTO_R_X86_64_RELATIVE:
    *where = load_bias + (uint64_t)addend;
    return 0;
  case ATTO_R_X86_64_64:
  case ATTO_R_X86_64_GLOB_DAT:
  case ATTO_R_X86_64_JUMP_SLOT:
    *where = sym_value + (uint64_t)addend;
    return 0;
  default:
    return -2;
  }
}

const struct atto_elf64_sym *
atto_elf_lookup(const struct atto_elf64_sym *symtab, size_t sym_count,
                const char *strtab, size_t strsz, const char *name,
                int *weak_undefined) {
  size_t i;

  if (weak_undefined != NULL)
    *weak_undefined = 0;
  if (symtab == NULL || strtab == NULL || name == NULL)
    return NULL;
  for (i = 0; i < sym_count; i++) {
    const struct atto_elf64_sym *sym = &symtab[i];
    const char *sname;
    unsigned char bind;

    if (sym->st_name == 0 || sym->st_name >= strsz)
      continue;
    if (sym->st_shndx == 0) {
      bind = sym->st_info >> 4;
      sname = strtab + sym->st_name;
      if (bind == 2 && streq(sname, name)) {
        if (weak_undefined != NULL)
          *weak_undefined = 1;
        return NULL;
      }
      continue;
    }
    sname = strtab + sym->st_name;
    if (streq(sname, name))
      return sym;
  }
  return NULL;
}

size_t atto_elf_collect_needed(const uint64_t *dyn_tags,
                               const uint64_t *dyn_vals, size_t dyn_count,
                               const char *strtab, size_t strsz,
                               const char **out, size_t out_cap) {
  size_t i;
  size_t n = 0;

  if (dyn_tags == NULL || dyn_vals == NULL || strtab == NULL)
    return 0;
  for (i = 0; i < dyn_count; i++) {
    if (dyn_tags[i] != 1) /* DT_NEEDED */
      continue;
    if (dyn_vals[i] >= strsz)
      continue;
    if (n < out_cap)
      out[n] = strtab + dyn_vals[i];
    n++;
  }
  return n;
}

size_t atto_ldso_build_auxv(uint64_t *out, size_t cap, uint64_t phdr,
                            uint64_t phent, uint64_t phnum, uint64_t entry,
                            uint64_t base, uint64_t pagesz) {
  size_t n = 0;

#define PUSH(k, v)                                                             \
  do {                                                                         \
    if (n + 2 <= cap) {                                                        \
      out[n] = (k);                                                            \
      out[n + 1] = (v);                                                        \
    }                                                                          \
    n += 2;                                                                    \
  } while (0)

  PUSH(AT_PHDR, phdr);
  PUSH(AT_PHENT, phent);
  PUSH(AT_PHNUM, phnum);
  PUSH(AT_PAGESZ, pagesz);
  PUSH(AT_BASE, base);
  PUSH(AT_ENTRY, entry);
  PUSH(AT_NULL, 0);
#undef PUSH
  return n;
}
