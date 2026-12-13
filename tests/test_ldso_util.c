/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ldso_util.h>

#include "test.h"

#include <stdint.h>
#include <string.h>

static void make_valid_ehdr(struct atto_elf64_ehdr *eh) {
  memset(eh, 0, sizeof(*eh));
  eh->e_ident[0] = 0x7f;
  eh->e_ident[1] = 'E';
  eh->e_ident[2] = 'L';
  eh->e_ident[3] = 'F';
  eh->e_ident[4] = 2;
  eh->e_ident[5] = 1;
  eh->e_type = 3; /* ET_DYN */
  eh->e_machine = 62;
  eh->e_phoff = sizeof(*eh);
  eh->e_phentsize = sizeof(struct atto_elf64_phdr);
  eh->e_phnum = 1;
}

void test_ldso_validate_ehdr_ok(void) {
  struct atto_elf64_ehdr eh;

  make_valid_ehdr(&eh);
  TEST_ASSERT_EQ_INT(0, atto_elf_validate_ehdr(&eh, sizeof(eh) + 56));
}

void test_ldso_validate_ehdr_rejects_bad_magic(void) {
  struct atto_elf64_ehdr eh;

  make_valid_ehdr(&eh);
  eh.e_ident[1] = 'X';
  TEST_ASSERT(atto_elf_validate_ehdr(&eh, sizeof(eh) + 56) != 0);
}

void test_ldso_validate_ehdr_rejects_overflow(void) {
  struct atto_elf64_ehdr eh;

  make_valid_ehdr(&eh);
  eh.e_phoff = (uint64_t)-10;
  TEST_ASSERT(atto_elf_validate_ehdr(&eh, 4096) != 0);
}

void test_ldso_reloc_relative(void) {
  uint64_t where = 0;

  TEST_ASSERT_EQ_INT(0, atto_elf_reloc_apply(ATTO_R_X86_64_RELATIVE, &where,
                                             0x400000, 0, 0x1234));
  TEST_ASSERT_EQ_UINT(0x401234ULL, where);
}

void test_ldso_reloc_symbolic(void) {
  uint64_t where = 0;

  TEST_ASSERT_EQ_INT(0, atto_elf_reloc_apply(ATTO_R_X86_64_JUMP_SLOT, &where,
                                             0x400000, 0x500010, 0));
  TEST_ASSERT_EQ_UINT(0x500010ULL, where);
  where = 0;
  TEST_ASSERT_EQ_INT(
      0, atto_elf_reloc_apply(ATTO_R_X86_64_GLOB_DAT, &where, 0, 0x8000, 8));
  TEST_ASSERT_EQ_UINT(0x8008ULL, where);
  where = 0;
  TEST_ASSERT_EQ_INT(
      0, atto_elf_reloc_apply(ATTO_R_X86_64_64, &where, 0, 0x1000, 4));
  TEST_ASSERT_EQ_UINT(0x1004ULL, where);
}

void test_ldso_reloc_unsupported(void) {
  uint64_t where = 0;

  TEST_ASSERT(atto_elf_reloc_apply(999, &where, 0, 0, 0) < 0);
}

void test_ldso_lookup_symbol_and_weak(void) {
  struct atto_elf64_sym syms[3];
  const char strtab[] = "\0foo\0bar\0weak_undef\0";
  const struct atto_elf64_sym *s;
  int weak = 0;

  memset(syms, 0, sizeof(syms));
  syms[1].st_name = 1; /* foo */
  syms[1].st_shndx = 1;
  syms[1].st_value = 0x123;
  syms[1].st_info = (1u << 4) | 2u; /* global func */
  syms[2].st_name = 9;              /* weak_undef */
  syms[2].st_shndx = 0;             /* undefined */
  syms[2].st_info = (2u << 4) | 2u; /* weak */

  s = atto_elf_lookup(syms, 3, strtab, sizeof(strtab), "foo", &weak);
  TEST_ASSERT(s != NULL);
  TEST_ASSERT_EQ_UINT(0x123ULL, s->st_value);
  TEST_ASSERT_EQ_INT(0, weak);

  s = atto_elf_lookup(syms, 3, strtab, sizeof(strtab), "missing", &weak);
  TEST_ASSERT(s == NULL);
  TEST_ASSERT_EQ_INT(0, weak);

  s = atto_elf_lookup(syms, 3, strtab, sizeof(strtab), "weak_undef", &weak);
  TEST_ASSERT(s == NULL);
  TEST_ASSERT_EQ_INT(1, weak);
}

void test_ldso_collect_needed(void) {
  /* DT_NULL=0, DT_NEEDED=1 */
  uint64_t tags[] = {1, 6, 1, 0};
  uint64_t vals[] = {0, 0, 8, 0};
  const char strtab[] = "liba.so\0libb.so\0";
  const char *out[4];
  size_t n;

  n = atto_elf_collect_needed(tags, vals, 4, strtab, sizeof(strtab), out, 4);
  TEST_ASSERT_EQ_UINT(2, n);
  TEST_ASSERT(strcmp(out[0], "liba.so") == 0);
  TEST_ASSERT(strcmp(out[1], "libb.so") == 0);
}

void test_ldso_auxv_build(void) {
  uint64_t aux[32];
  size_t n;

  n = atto_ldso_build_auxv(aux, 32, 0x400040, 56, 5, 0x401000, 0x70000000,
                           4096);
  TEST_ASSERT_EQ_UINT(14, n);     /* 7 entries * 2 */
  TEST_ASSERT_EQ_UINT(3, aux[0]); /* AT_PHDR */
  TEST_ASSERT_EQ_UINT(0x400040ULL, aux[1]);
  TEST_ASSERT_EQ_UINT(9, aux[10]); /* AT_ENTRY */
  TEST_ASSERT_EQ_UINT(0x401000ULL, aux[11]);
  TEST_ASSERT_EQ_UINT(0, aux[12]);
  TEST_ASSERT_EQ_UINT(0, aux[13]);
}
