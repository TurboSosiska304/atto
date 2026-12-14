/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ao.h>
#include <atto/ao_exports.h>
#include <atto/errno.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/vfs.h>

#include <stdint.h>

#define EI_NIDENT 16
#define ELFMAG0 0x7f
#define ELFMAG1 'E'
#define ELFMAG2 'L'
#define ELFMAG3 'F'
#define ELFCLASS64 2
#define ELFDATA2LSB 1
#define EV_CURRENT 1
#define ET_REL 1
#define EM_X86_64 62
#define SHT_NULL 0
#define SHT_PROGBITS 1
#define SHT_SYMTAB 2
#define SHT_STRTAB 3
#define SHT_RELA 4
#define SHT_NOBITS 8
#define SHF_WRITE 0x1
#define SHF_ALLOC 0x2
#define SHF_EXECINSTR 0x4
#define SHF_MERGE 0x10
#define SHF_STRINGS 0x20
#define SHF_INFO_LINK 0x40
#define SHN_UNDEF 0
#define SHN_ABS 0xfff1
#define STB_LOCAL 0
#define STB_GLOBAL 1
#define STB_WEAK 2
#define STT_NOTYPE 0
#define STT_OBJECT 1
#define STT_FUNC 2
#define STT_SECTION 3
#define STT_FILE 4
#define STV_DEFAULT 0
#define STV_HIDDEN 2
#define R_X86_64_NONE 0
#define R_X86_64_64 1
#define R_X86_64_PC32 2
#define R_X86_64_PLT32 4
#define R_X86_64_32 10
#define R_X86_64_32S 11

typedef struct {
  uint8_t e_ident[EI_NIDENT];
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
} Elf64_Ehdr;

typedef struct {
  uint32_t sh_name;
  uint32_t sh_type;
  uint64_t sh_flags;
  uint64_t sh_addr;
  uint64_t sh_offset;
  uint64_t sh_size;
  uint32_t sh_link;
  uint32_t sh_info;
  uint64_t sh_addralign;
  uint64_t sh_entsize;
} Elf64_Shdr;

typedef struct {
  uint32_t st_name;
  uint8_t st_info;
  uint8_t st_other;
  uint16_t st_shndx;
  uint64_t st_value;
  uint64_t st_size;
} Elf64_Sym;

typedef struct {
  uint64_t r_offset;
  uint64_t r_info;
  int64_t r_addend;
} Elf64_Rela;

static struct ao_module *ao_modules;
#ifndef ATTO_AO_SIG_POLICY_DEFAULT
#define ATTO_AO_SIG_POLICY_DEFAULT AO_SIG_ENFORCE
#endif
static enum ao_sig_policy ao_policy = ATTO_AO_SIG_POLICY_DEFAULT;

static uint32_t elf_r_type(uint64_t info) {
  return (uint32_t)info;
}
static uint32_t elf_r_sym(uint64_t info) {
  return (uint32_t)(info >> 32);
}
static unsigned char elf_st_bind(unsigned char info) {
  return info >> 4;
}
static int checked_add_u64(uint64_t a, uint64_t b, uint64_t *out) {
  if (UINT64_MAX - a < b) {
    return -1;
  }
  *out = a + b;
  return 0;
}

static int in_range(uint64_t off, uint64_t size, uint64_t total) {
  uint64_t end;

  if (checked_add_u64(off, size, &end) != 0) {
    return 0;
  }
  return end <= total;
}

static const Elf64_Shdr *shdr_at(const uint8_t *elf, size_t elf_len,
                                 const Elf64_Ehdr *eh, uint16_t idx) {
  uint64_t off;

  if (idx >= eh->e_shnum) {
    return NULL;
  }
  off = eh->e_shoff + (uint64_t)idx * eh->e_shentsize;
  if (!in_range(off, sizeof(Elf64_Shdr), elf_len)) {
    return NULL;
  }
  return (const Elf64_Shdr *)(elf + off);
}

static const char *sh_name(const uint8_t *elf, size_t elf_len,
                           const Elf64_Ehdr *eh, const Elf64_Shdr *sh) {
  const Elf64_Shdr *shstr;
  const char *strs;
  uint64_t off;
  size_t i;

  if (eh->e_shstrndx >= eh->e_shnum) {
    return NULL;
  }
  shstr = shdr_at(elf, elf_len, eh, eh->e_shstrndx);
  if (shstr == NULL || shstr->sh_type != SHT_STRTAB) {
    return NULL;
  }
  if (!in_range(shstr->sh_offset, shstr->sh_size, elf_len)) {
    return NULL;
  }
  if (sh->sh_name >= shstr->sh_size) {
    return NULL;
  }
  strs = (const char *)(elf + shstr->sh_offset);
  off = sh->sh_name;
  for (i = (size_t)off; i < (size_t)shstr->sh_size; i++) {
    if (strs[i] == '\0') {
      return strs + off;
    }
  }
  return NULL;
}

static int strncmp_local(const char *a, const char *b, size_t n) {
  size_t i;

  for (i = 0; i < n; i++) {
    unsigned char ca = (unsigned char)a[i];
    unsigned char cb = (unsigned char)b[i];

    if (ca != cb) {
      return (int)ca - (int)cb;
    }
    if (ca == '\0') {
      return 0;
    }
  }
  return 0;
}

static int streq(const char *a, const char *b) {
  if (a == NULL || b == NULL) {
    return 0;
  }
  return strcmp(a, b) == 0;
}

static int is_allowed_alloc_name(const char *name) {
  if (name == NULL) {
    return 0;
  }
  if (strcmp(name, ".text") == 0 || strncmp_local(name, ".text.", 6) == 0 ||
      strcmp(name, ".ltext") == 0 || strncmp_local(name, ".ltext.", 7) == 0) {
    return 1;
  }
  if (strcmp(name, ".rodata") == 0 || strncmp_local(name, ".rodata.", 8) == 0 ||
      strcmp(name, ".lrodata") == 0 ||
      strncmp_local(name, ".lrodata.", 9) == 0) {
    return 1;
  }
  if (strcmp(name, ".data") == 0 || strncmp_local(name, ".data.", 6) == 0 ||
      strcmp(name, ".ldata") == 0 || strncmp_local(name, ".ldata.", 7) == 0) {
    return 1;
  }
  if (strcmp(name, ".bss") == 0 || strncmp_local(name, ".bss.", 5) == 0 ||
      strcmp(name, ".lbss") == 0 || strncmp_local(name, ".lbss.", 6) == 0) {
    return 1;
  }
  return 0;
}
struct ao_load_ctx {
  const uint8_t *elf;
  size_t elf_len;
  const Elf64_Ehdr *eh;
  const Elf64_Shdr *sh;
  const char *names[128];
  uint8_t *addrs[128];
  uint64_t sizes[128];
  uint16_t modinfo_idx;
  uint16_t sig_idx;
  uint16_t sym_idx;
  uint16_t str_idx;
  uint8_t *load_base;
  size_t load_size;
  uint64_t load_pages;
};

static void ctx_zero(struct ao_load_ctx *ctx) {
  memset(ctx, 0, sizeof(*ctx));
}

static int validate_ehdr(const Elf64_Ehdr *eh, size_t elf_len) {
  if (eh->e_ident[0] != ELFMAG0 || eh->e_ident[1] != ELFMAG1 ||
      eh->e_ident[2] != ELFMAG2 || eh->e_ident[3] != ELFMAG3) {
    return -ENOEXEC;
  }
  if (eh->e_ident[4] != ELFCLASS64 || eh->e_ident[5] != ELFDATA2LSB ||
      eh->e_ident[6] != EV_CURRENT) {
    return -ENOEXEC;
  }
  if (eh->e_type != ET_REL || eh->e_machine != EM_X86_64 ||
      eh->e_version != EV_CURRENT) {
    return -ENOEXEC;
  }
  if (eh->e_ehsize != sizeof(Elf64_Ehdr) ||
      eh->e_shentsize != sizeof(Elf64_Shdr)) {
    return -ENOEXEC;
  }
  if (eh->e_shoff == 0 || eh->e_shnum < 4 || eh->e_shnum > 128) {
    return -ENOEXEC;
  }
  if (eh->e_phoff != 0 || eh->e_phnum != 0) {
    return -ENOEXEC;
  }
  if (!in_range(eh->e_shoff, (uint64_t)eh->e_shnum * eh->e_shentsize,
                elf_len)) {
    return -ENOEXEC;
  }
  return 0;
}
static int validate_sections(struct ao_load_ctx *ctx) {
  uint16_t i;
  int have_modinfo = 0;
  int have_sym = 0;

  if (ctx->eh->e_shstrndx >= ctx->eh->e_shnum) {
    return -ENOEXEC;
  }
  for (i = 0; i < ctx->eh->e_shnum; i++) {
    const Elf64_Shdr *sh = shdr_at(ctx->elf, ctx->elf_len, ctx->eh, i);
    const char *name;

    if (sh == NULL) {
      return -ENOEXEC;
    }
    name = sh_name(ctx->elf, ctx->elf_len, ctx->eh, sh);
    if (name == NULL) {
      return -ENOEXEC;
    }
    ctx->names[i] = name;

    if (sh->sh_addralign != 0 &&
        (sh->sh_addralign & (sh->sh_addralign - 1)) != 0) {
      return -ENOEXEC;
    }
    if (sh->sh_type == SHT_NOBITS) {
      if (strncmp_local(name, ".bss", 4) != 0 &&
          strncmp_local(name, ".lbss", 5) != 0) {
        return -ENOEXEC;
      }
    } else {
      if (!in_range(sh->sh_offset, sh->sh_size, ctx->elf_len)) {
        return -ENOEXEC;
      }
    }

    if ((sh->sh_flags & SHF_ALLOC) != 0) {
      if ((sh->sh_flags & SHF_WRITE) != 0 &&
          (sh->sh_flags & SHF_EXECINSTR) != 0) {
        return -ENOEXEC;
      }
      if (sh->sh_addr != 0) {
        return -ENOEXEC;
      }
      if (sh->sh_addralign > 4096) {
        return -ENOEXEC;
      }
      if (!is_allowed_alloc_name(name) &&
          !(strncmp_local(name, ".atto.", 6) == 0)) {
        return -ENOEXEC;
      }
      if (strncmp_local(name, ".atto.", 6) == 0) {
        return -ENOEXEC; /* unknown alloc .atto.* rejected; .atto.modinfo is
                            non-alloc */
      }
    }

    if (sh->sh_type == SHT_RELA) {
      if (sh->sh_entsize != sizeof(Elf64_Rela)) {
        return -ENOEXEC;
      }
    }

    if (streq(name, ".atto.modinfo")) {
      if (have_modinfo) {
        return -ENOEXEC;
      }
      have_modinfo = 1;
      ctx->modinfo_idx = i;
    } else if (streq(name, ".atto.sig")) {
      if (ctx->sig_idx != 0) {
        return -ENOEXEC;
      }
      ctx->sig_idx = i;
    } else if (streq(name, ".symtab")) {
      if (sh->sh_type != SHT_SYMTAB) {
        return -ENOEXEC;
      }
      ctx->sym_idx = i;
      have_sym = 1;
    } else if (streq(name, ".strtab")) {
      if (sh->sh_type != SHT_STRTAB) {
        return -ENOEXEC;
      }
      ctx->str_idx = i;
    }

    /* reject obviously forbidden sections */
    if (sh->sh_type == 6 /* SHT_DYNAMIC */ ||
        sh->sh_type == 11 /* SHT_DYNSYM */) {
      return -ENOEXEC;
    }
    if (streq(name, ".eh_frame") || streq(name, ".eh_frame_hdr") ||
        streq(name, ".dynamic") || streq(name, ".dynstr") ||
        streq(name, ".got") || streq(name, ".plt")) {
      return -ENOEXEC;
    }
  }

  if (!have_modinfo || !have_sym || ctx->str_idx == 0) {
    return -ENOEXEC;
  }
  return 0;
}
static uint64_t align_up_u64(uint64_t v, uint64_t a) {
  if (a == 0) {
    return v;
  }
  return (v + a - 1) & ~(a - 1);
}

static int alloc_sections(struct ao_load_ctx *ctx) {
  uint16_t i;
  uint64_t off = 0;

  for (i = 0; i < ctx->eh->e_shnum; i++) {
    const Elf64_Shdr *sh = shdr_at(ctx->elf, ctx->elf_len, ctx->eh, i);
    uint64_t a;

    if (sh == NULL) {
      return -ENOEXEC;
    }
    if ((sh->sh_flags & SHF_ALLOC) == 0) {
      continue;
    }
    a = sh->sh_addralign == 0 ? 1 : sh->sh_addralign;
    off = align_up_u64(off, a);
    ctx->addrs[i] = (uint8_t *)(uintptr_t)off; /* temp offset */
    off += sh->sh_size;
    off = align_up_u64(off, 16);
    if (off > (4u * 1024u * 1024u)) {
      return -ENOMEM;
    }
  }

  ctx->load_size = (size_t)align_up_u64(off, ATTO_PAGE_SIZE);
  if (ctx->load_size == 0) {
    ctx->load_size = ATTO_PAGE_SIZE;
  }
  ctx->load_pages = (ctx->load_size + ATTO_PAGE_SIZE - 1) / ATTO_PAGE_SIZE;
  {
    uint64_t phys = phys_alloc_pages(ctx->load_pages);

    if (phys == 0) {
      return -ENOMEM;
    }
    ctx->load_base = (uint8_t *)phys_to_virt(phys);
    memset(ctx->load_base, 0, ctx->load_size);
  }

  for (i = 0; i < ctx->eh->e_shnum; i++) {
    const Elf64_Shdr *sh = shdr_at(ctx->elf, ctx->elf_len, ctx->eh, i);

    if (sh == NULL || (sh->sh_flags & SHF_ALLOC) == 0) {
      continue;
    }
    ctx->addrs[i] = ctx->load_base + (uint64_t)(uintptr_t)ctx->addrs[i];
    ctx->sizes[i] = sh->sh_size;
    if (sh->sh_type != SHT_NOBITS) {
      memcpy(ctx->addrs[i], ctx->elf + sh->sh_offset, (size_t)sh->sh_size);
    }
  }
  return 0;
}
static const Elf64_Sym *sym_at(struct ao_load_ctx *ctx, uint32_t idx,
                               uint32_t *count_out) {
  const Elf64_Shdr *symsh =
      shdr_at(ctx->elf, ctx->elf_len, ctx->eh, ctx->sym_idx);
  uint32_t count;

  if (symsh == NULL || symsh->sh_entsize != sizeof(Elf64_Sym)) {
    return NULL;
  }
  count = (uint32_t)(symsh->sh_size / sizeof(Elf64_Sym));
  if (count_out) {
    *count_out = count;
  }
  if (idx >= count) {
    return NULL;
  }
  if (!in_range(symsh->sh_offset + (uint64_t)idx * sizeof(Elf64_Sym),
                sizeof(Elf64_Sym), ctx->elf_len)) {
    return NULL;
  }
  return (const Elf64_Sym *)(ctx->elf + symsh->sh_offset) + idx;
}

static const char *sym_name(struct ao_load_ctx *ctx, const Elf64_Sym *sym) {
  const Elf64_Shdr *strsh =
      shdr_at(ctx->elf, ctx->elf_len, ctx->eh, ctx->str_idx);
  const char *strs;
  size_t i;

  if (strsh == NULL || strsh->sh_type != SHT_STRTAB) {
    return NULL;
  }
  if (!in_range(strsh->sh_offset, strsh->sh_size, ctx->elf_len)) {
    return NULL;
  }
  if (sym->st_name >= strsh->sh_size) {
    return NULL;
  }
  strs = (const char *)(ctx->elf + strsh->sh_offset);
  for (i = sym->st_name; i < strsh->sh_size; i++) {
    if (strs[i] == '\0') {
      return strs + sym->st_name;
    }
  }
  return NULL;
}

static int resolve_symbol(struct ao_load_ctx *ctx, const Elf64_Sym *sym,
                          uint64_t *out) {
  unsigned char bind = elf_st_bind(sym->st_info);
  uint16_t shndx = sym->st_shndx;
  const char *name;

  if (shndx == SHN_ABS) {
    *out = sym->st_value;
    return 0;
  }
  if (shndx != SHN_UNDEF) {
    if (shndx >= ctx->eh->e_shnum || ctx->addrs[shndx] == NULL) {
      return -ENOEXEC;
    }
    *out = (uint64_t)(uintptr_t)ctx->addrs[shndx] + sym->st_value;
    return 0;
  }

  name = sym_name(ctx, sym);
  if (name == NULL || name[0] == '\0') {
    return -ENOENT;
  }
  {
    const struct ao_export *exp = ao_export_lookup(name, "atto-1");

    if (exp != NULL) {
      *out = (uint64_t)exp->addr;
      return 0;
    }
  }
  if (bind == STB_WEAK) {
    *out = 0;
    return 0;
  }
  printk("ao: unresolved symbol: %s\n", name);
  return -ENOENT;
}
static int apply_relocations(struct ao_load_ctx *ctx) {
  uint16_t i;

  for (i = 0; i < ctx->eh->e_shnum; i++) {
    const Elf64_Shdr *relsh = shdr_at(ctx->elf, ctx->elf_len, ctx->eh, i);
    const Elf64_Shdr *tgt;
    const Elf64_Rela *rels;
    uint32_t count;
    uint32_t j;

    if (relsh == NULL || relsh->sh_type != SHT_RELA) {
      continue;
    }
    if (relsh->sh_info >= ctx->eh->e_shnum) {
      return -ENOEXEC;
    }
    tgt = shdr_at(ctx->elf, ctx->elf_len, ctx->eh, (uint16_t)relsh->sh_info);
    if (tgt == NULL || (tgt->sh_flags & SHF_ALLOC) == 0) {
      return -ENOEXEC;
    }
    if (ctx->addrs[relsh->sh_info] == NULL) {
      return -ENOEXEC;
    }
    if (!in_range(relsh->sh_offset, relsh->sh_size, ctx->elf_len)) {
      return -ENOEXEC;
    }
    rels = (const Elf64_Rela *)(ctx->elf + relsh->sh_offset);
    count = (uint32_t)(relsh->sh_size / sizeof(Elf64_Rela));

    for (j = 0; j < count; j++) {
      uint32_t type = elf_r_type(rels[j].r_info);
      uint32_t symi = elf_r_sym(rels[j].r_info);
      const Elf64_Sym *sym;
      uint64_t S = 0;
      uint64_t P;
      uint64_t where;
      uint8_t *loc;
      int64_t A = rels[j].r_addend;

      if (rels[j].r_offset >= tgt->sh_size) {
        return -ENOEXEC;
      }
      where =
          (uint64_t)(uintptr_t)ctx->addrs[relsh->sh_info] + rels[j].r_offset;
      (void)where;
      loc = ctx->addrs[relsh->sh_info] + rels[j].r_offset;
      P = (uint64_t)(uintptr_t)loc;

      if (type == R_X86_64_NONE) {
        continue;
      }

      sym = sym_at(ctx, symi, NULL);
      if (sym == NULL) {
        return -ENOEXEC;
      }
      {
        int rc = resolve_symbol(ctx, sym, &S);

        if (rc != 0) {
          return rc;
        }
      }

      switch (type) {
      case R_X86_64_64: {
        uint64_t v = S + (uint64_t)A;

        memcpy(loc, &v, sizeof(v));
        break;
      }
      case R_X86_64_PC32:
      case R_X86_64_PLT32: {
        int64_t v = (int64_t)(S + (uint64_t)A) - (int64_t)P;

        if (v < INT32_MIN || v > INT32_MAX) {
          return -ERANGE;
        }
        {
          int32_t v32 = (int32_t)v;

          memcpy(loc, &v32, sizeof(v32));
        }
        break;
      }
      case R_X86_64_32: {
        uint64_t v = S + (uint64_t)A;

        if (v > 0xffffffffu) {
          return -ERANGE;
        }
        {
          uint32_t v32 = (uint32_t)v;

          memcpy(loc, &v32, sizeof(v32));
        }
        break;
      }
      case R_X86_64_32S: {
        int64_t v = (int64_t)(S + (uint64_t)A);

        if (v < INT32_MIN || v > INT32_MAX) {
          return -ERANGE;
        }
        {
          int32_t v32 = (int32_t)v;

          memcpy(loc, &v32, sizeof(v32));
        }
        break;
      }
      default:
        printk("ao: unsupported relocation type %u\n", (unsigned int)type);
        return -ENOEXEC;
      }
    }
  }
  return 0;
}
static int find_symbol_addr(struct ao_load_ctx *ctx, const char *name,
                            uint64_t *out) {
  uint32_t count = 0;
  uint32_t i;

  (void)sym_at(ctx, 0, &count);
  for (i = 0; i < count; i++) {
    const Elf64_Sym *sym = sym_at(ctx, i, NULL);
    const char *sname;
    unsigned char bind;

    if (sym == NULL) {
      return -ENOEXEC;
    }
    bind = elf_st_bind(sym->st_info);
    if (sym->st_shndx == SHN_UNDEF || sym->st_shndx == SHN_ABS) {
      continue;
    }
    if (bind != STB_GLOBAL) {
      continue;
    }
    sname = sym_name(ctx, sym);
    if (sname != NULL && strcmp(sname, name) == 0) {
      if (sym->st_shndx >= ctx->eh->e_shnum ||
          ctx->addrs[sym->st_shndx] == NULL) {
        return -ENOEXEC;
      }
      *out = (uint64_t)(uintptr_t)ctx->addrs[sym->st_shndx] + sym->st_value;
      return 0;
    }
  }
  return -ENOENT;
}

static void restore_load_pages(void *load_base, size_t load_size) {
  uint64_t cr3 = paging_kernel_cr3();
  uint64_t base = (uint64_t)(uintptr_t)load_base;
  uint64_t p;

  if (load_base == NULL || load_size == 0)
    return;

  for (p = base; p < base + load_size; p += ATTO_PAGE_SIZE)
    (void)paging_protect_page_in(cr3, p, PAGING_WRITABLE | PAGING_NO_EXECUTE,
                                 0);
}

static void protect_sections(struct ao_load_ctx *ctx) {
  /*
   * Best-effort W^X on the direct-mapped pages we allocated. Sections may
   * share a 4KB page, so compute a per-page union before applying flags.
   */
  uint64_t cr3 = paging_kernel_cr3();
  uint64_t base = (uint64_t)(uintptr_t)ctx->load_base;
  uint64_t p;

  if (ctx->load_base == NULL || ctx->load_size == 0)
    return;

  for (p = base; p < base + ctx->load_size; p += ATTO_PAGE_SIZE) {
    bool needs_exec = false;
    bool needs_write = false;
    bool needs_alloc = false;
    uint16_t i;

    for (i = 0; i < ctx->eh->e_shnum; i++) {
      const Elf64_Shdr *sh = shdr_at(ctx->elf, ctx->elf_len, ctx->eh, i);
      uint64_t sbase;
      uint64_t send;

      if (sh == NULL || (sh->sh_flags & SHF_ALLOC) == 0 ||
          ctx->addrs[i] == NULL || sh->sh_size == 0) {
        continue;
      }
      sbase = (uint64_t)(uintptr_t)ctx->addrs[i];
      send = sbase + sh->sh_size;
      if (send <= p || sbase >= p + ATTO_PAGE_SIZE)
        continue;
      needs_alloc = true;
      if ((sh->sh_flags & SHF_EXECINSTR) != 0)
        needs_exec = true;
      if ((sh->sh_flags & SHF_WRITE) != 0)
        needs_write = true;
    }

    if (!needs_alloc)
      continue;
    if (needs_exec && needs_write) {
      /*
       * W^X conflict: a single 4KB page contains both executable and
       * writable sections. Keep it non-executable to preserve W^X.
       */
      printk("ao: W+X module page %p, forcing RW+NX\n", (void *)p);
      (void)paging_protect_page_in(cr3, p, PAGING_WRITABLE | PAGING_NO_EXECUTE,
                                   0);
    } else if (needs_exec) {
      (void)paging_protect_page_in(cr3, p, 0,
                                   PAGING_WRITABLE | PAGING_NO_EXECUTE);
    } else if (needs_write) {
      (void)paging_protect_page_in(cr3, p, PAGING_WRITABLE | PAGING_NO_EXECUTE,
                                   0);
    } else {
      (void)paging_protect_page_in(cr3, p, PAGING_NO_EXECUTE, PAGING_WRITABLE);
    }
  }
}
static int verify_signature_if_needed(struct ao_load_ctx *ctx,
                                      enum ao_sig_policy policy) {
  const Elf64_Shdr *sigsh;
  const struct atto_modsig_header *hdr;
  const uint8_t *key_id;
  const uint8_t *sig;
  const uint8_t *payload_hash;
  int rc;

  if (ctx->sig_idx == 0) {
    if (policy == AO_SIG_ENFORCE) {
      printk("ao: unsigned module rejected (enforce)\n");
      return -EACCES;
    }
    if (policy == AO_SIG_WARN) {
      printk("ao: unsigned module loaded (warn)\n");
    }
    return 0;
  }

  sigsh = shdr_at(ctx->elf, ctx->elf_len, ctx->eh, ctx->sig_idx);
  if (sigsh == NULL ||
      !in_range(sigsh->sh_offset, sigsh->sh_size, ctx->elf_len)) {
    return -EINVAL;
  }
  rc = ao_modsig_parse(ctx->elf + sigsh->sh_offset, (size_t)sigsh->sh_size,
                       &hdr, &key_id, &sig, &payload_hash);
  if (rc != 0) {
    printk("ao: invalid .atto.sig: %d\n", rc);
    if (policy == AO_SIG_OFF) {
      return 0;
    }
    return rc;
  }

  return ao_sig_verify_elf(ctx->elf, ctx->elf_len, (size_t)sigsh->sh_offset,
                           (size_t)sigsh->sh_size, hdr, key_id, sig,
                           payload_hash, policy);
}

int ao_load_elf(const void *elf, size_t elf_len, enum ao_sig_policy policy,
                struct ao_module **out) {
  struct ao_load_ctx ctx;
  const Elf64_Shdr *modsh;
  struct ao_modinfo_view info;
  struct ao_module *mod;
  uint64_t init_addr = 0;
  uint64_t exit_addr = 0;
  int rc;

  if (out) {
    *out = NULL;
  }
  if (elf == NULL || elf_len < sizeof(Elf64_Ehdr)) {
    return -EINVAL;
  }
  ctx_zero(&ctx);
  ctx.elf = (const uint8_t *)elf;
  ctx.elf_len = elf_len;
  ctx.eh = (const Elf64_Ehdr *)elf;

  rc = validate_ehdr(ctx.eh, elf_len);
  if (rc != 0) {
    return rc;
  }
  rc = validate_sections(&ctx);
  if (rc != 0) {
    return rc;
  }

  modsh = shdr_at(ctx.elf, ctx.elf_len, ctx.eh, ctx.modinfo_idx);
  if (modsh == NULL ||
      !in_range(modsh->sh_offset, modsh->sh_size, ctx.elf_len)) {
    return -ENOEXEC;
  }
  rc = ao_modinfo_parse(ctx.elf + modsh->sh_offset, (size_t)modsh->sh_size,
                        &info);
  if (rc != 0) {
    printk("ao: invalid .atto.modinfo: %d\n", rc);
    return rc;
  }

  if (ao_find_module(info.name) != NULL) {
    return -EEXIST;
  }

  rc = verify_signature_if_needed(&ctx, policy);
  if (rc != 0) {
    return rc;
  }

  rc = alloc_sections(&ctx);
  if (rc != 0) {
    return rc;
  }
  rc = apply_relocations(&ctx);
  if (rc != 0) {
    restore_load_pages(ctx.load_base, ctx.load_size);
    phys_free_pages(virt_to_phys(ctx.load_base), ctx.load_pages);
    return rc;
  }

  if (info.init_symbol != NULL) {
    rc = find_symbol_addr(&ctx, info.init_symbol, &init_addr);
    if (rc != 0) {
      restore_load_pages(ctx.load_base, ctx.load_size);
      phys_free_pages(virt_to_phys(ctx.load_base), ctx.load_pages);
      return rc;
    }
  } else {
    restore_load_pages(ctx.load_base, ctx.load_size);
    phys_free_pages(virt_to_phys(ctx.load_base), ctx.load_pages);
    return -EINVAL;
  }
  if (info.exit_symbol != NULL) {
    rc = find_symbol_addr(&ctx, info.exit_symbol, &exit_addr);
    if (rc != 0) {
      restore_load_pages(ctx.load_base, ctx.load_size);
      phys_free_pages(virt_to_phys(ctx.load_base), ctx.load_pages);
      return rc;
    }
  }

  protect_sections(&ctx);

  mod = (struct ao_module *)kmalloc(sizeof(*mod));
  if (mod == NULL) {
    restore_load_pages(ctx.load_base, ctx.load_size);
    phys_free_pages(virt_to_phys(ctx.load_base), ctx.load_pages);
    return -ENOMEM;
  }
  memset(mod, 0, sizeof(*mod));
  {
    size_t n = strlen(info.name);

    if (n > 32) {
      n = 32;
    }
    memcpy(mod->name, info.name, n);
    mod->name[n] = '\0';
  }
  mod->version_major = info.hdr->module_version_major;
  mod->version_minor = info.hdr->module_version_minor;
  mod->version_patch = info.hdr->module_version_patch;
  mod->load_base = ctx.load_base;
  mod->load_size = ctx.load_size;
  mod->init_fn = (int (*)(void))(uintptr_t)init_addr;
  mod->exit_fn = (void (*)(void))(uintptr_t)exit_addr;
  mod->refcount = 1;
  mod->next = ao_modules;
  ao_modules = mod;

  {
    int init_rc = mod->init_fn();

    if (init_rc != 0) {
      ao_modules = mod->next;
      kfree(mod);
      restore_load_pages(ctx.load_base, ctx.load_size);
      phys_free_pages(virt_to_phys(ctx.load_base), ctx.load_pages);
      printk("ao: module init failed: %d\n", init_rc);
      return init_rc;
    }
  }

  printk("ao: loaded %s %u.%u.%u\n", mod->name,
         (unsigned int)mod->version_major, (unsigned int)mod->version_minor,
         (unsigned int)mod->version_patch);
  if (out) {
    *out = mod;
  }
  return 0;
}

struct ao_module *ao_find_module(const char *name) {
  struct ao_module *m = ao_modules;

  if (name == NULL) {
    return NULL;
  }
  while (m != NULL) {
    if (strcmp(m->name, name) == 0) {
      return m;
    }
    m = m->next;
  }
  return NULL;
}

void ao_list_modules(void) {
  struct ao_module *m = ao_modules;

  if (m == NULL) {
    printk("ao: modules: (none)\n");
    return;
  }
  while (m != NULL) {
    printk("ao: modules: %s %u.%u.%u refs=%u\n", m->name,
           (unsigned int)m->version_major, (unsigned int)m->version_minor,
           (unsigned int)m->version_patch, (unsigned int)m->refcount);
    m = m->next;
  }
}

size_t ao_collect_info(struct ao_module_info *out, size_t max) {
  struct ao_module *m = ao_modules;
  size_t count = 0;

  if (out == NULL || max == 0) {
    return 0;
  }
  while (m != NULL && count < max) {
    memset(&out[count], 0, sizeof(out[count]));
    memcpy(out[count].name, m->name, sizeof(out[count].name) - 1);
    out[count].name[sizeof(out[count].name) - 1] = '\0';
    out[count].version_major = m->version_major;
    out[count].version_minor = m->version_minor;
    out[count].version_patch = m->version_patch;
    out[count].refcount = m->refcount;
    count++;
    m = m->next;
  }
  return count;
}

int ao_unload_module(const char *name) {
  struct ao_module **pp = &ao_modules;
  struct ao_module *m;

  if (name == NULL) {
    return -EINVAL;
  }
  while (*pp != NULL) {
    if (strcmp((*pp)->name, name) == 0) {
      break;
    }
    pp = &(*pp)->next;
  }
  m = *pp;
  if (m == NULL) {
    return -ENOENT;
  }
  if (m->refcount != 1) {
    return -EBUSY;
  }
  if (m->exit_fn == NULL) {
    return -EBUSY;
  }
  m->exit_fn();
  *pp = m->next;
  restore_load_pages(m->load_base, m->load_size);
  phys_free_pages(virt_to_phys(m->load_base),
                  (m->load_size + ATTO_PAGE_SIZE - 1) / ATTO_PAGE_SIZE);
  printk("ao: unloaded %s\n", m->name);
  kfree(m);
  return 0;
}

static int ao_load_from_initramfs(const char *path, enum ao_sig_policy policy) {
  struct vfs_node *node;
  const void *data;
  size_t size;
  uint8_t *buf;
  int rc;

  node = vfs_lookup(path);
  if (node == NULL) {
    printk("ao: module not found: %s\n", path);
    return -ENOENT;
  }
  size = vfs_size(node);
  data = vfs_data(node);
  if (size == 0 || size > (8u * 1024u * 1024u)) {
    return -E2BIG;
  }
  buf = (uint8_t *)kmalloc(size);
  if (buf == NULL) {
    return -ENOMEM;
  }
  if (data != NULL) {
    memcpy(buf, data, size);
  } else {
    int n = vfs_read(node, buf, size, 0);
    if (n < 0 || (size_t)n != size) {
      kfree(buf);
      return -EIO;
    }
  }
  rc = ao_load_elf(buf, size, policy, NULL);
  kfree(buf);
  return rc;
}

static void ao_autoload(void) {
  const void *data = NULL;
  uint64_t size = 0;
  char path[128];
  char policy_name[16];
  enum ao_sig_policy policy = ao_policy;
  size_t i;
  size_t n;

  /* Optional policy override from initramfs: /ao-sig-policy contains
   * off|warn|enforce */
  {
    struct vfs_node *pn = vfs_lookup("/ao-sig-policy");
    if (pn != NULL && vfs_size(pn) > 0 && vfs_data(pn) != NULL) {
      data = vfs_data(pn);
      size = vfs_size(pn);
    } else {
      data = NULL;
      size = 0;
    }
  }
  if (data != NULL && size > 0) {
    n = (size_t)size;
    if (n >= sizeof(policy_name)) {
      n = sizeof(policy_name) - 1;
    }
    memcpy(policy_name, data, n);
    while (n > 0 && (policy_name[n - 1] == '\n' || policy_name[n - 1] == '\r' ||
                     policy_name[n - 1] == ' ')) {
      n--;
    }
    policy_name[n] = '\0';
    if (ao_sig_policy_from_name(policy_name, &policy) == 0) {
      printk("ao: sig policy=%s\n", ao_sig_policy_name(policy));
    } else {
      printk("ao: bad sig policy '%s'\n", policy_name);
      policy = ao_policy;
    }
  }

  /* Autoload list: /ao-autoload contains one path per line. */
  {
    struct vfs_node *an = vfs_lookup("/ao-autoload");
    if (an == NULL || vfs_size(an) == 0) {
      return;
    }
    data = vfs_data(an);
    size = vfs_size(an);
    if (data == NULL) {
      return;
    }
  }

  n = 0;
  for (i = 0; i <= (size_t)size; i++) {
    char c = (i == (size_t)size) ? '\n' : ((const char *)data)[i];

    if (c == '\n' || c == '\r') {
      if (n > 0) {
        int rc;

        path[n] = '\0';
        printk("ao: autoload %s\n", path);
        rc = ao_load_from_initramfs(path, policy);
        if (rc != 0) {
          printk("ao: autoload failed %s rc=%d\n", path, rc);
        } else {
          ao_list_modules();
        }
        n = 0;
      }
      continue;
    }
    if (n + 1 < sizeof(path)) {
      path[n++] = c;
    }
  }

  /* Optional unload request: /ao-unload contains module name. */
  {
    struct vfs_node *un = vfs_lookup("/ao-unload");

    data = NULL;
    size = 0;
    if (un != NULL && vfs_size(un) > 0 && vfs_data(un) != NULL) {
      data = vfs_data(un);
      size = vfs_size(un);
    }
  }
  if (data != NULL && size > 0) {
    n = (size_t)size;
    if (n >= sizeof(path)) {
      n = sizeof(path) - 1;
    }
    memcpy(path, data, n);
    while (n > 0 &&
           (path[n - 1] == '\n' || path[n - 1] == '\r' || path[n - 1] == ' ')) {
      n--;
    }
    path[n] = '\0';
    if (path[0] != '\0') {
      int rc = ao_unload_module(path);
      if (rc == 0) {
        ao_list_modules();
      } else {
        printk("ao: unload failed %s rc=%d\n", path, rc);
      }
    }
  }
}

void ao_init(void) {
  printk("ao: module loader ready (sig=%s)\n", ao_sig_policy_name(ao_policy));
  ao_autoload();
}
