/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Minimal userland dynamic loader for atto.
 *
 * The kernel loads this ET_EXEC interpreter at a fixed address and passes a
 * Linux-style initial stack (argc/argv/envp/auxv). This loader maps DT_NEEDED
 * shared objects, applies eager relocations, then transfers control to
 * AT_ENTRY.
 *
 * Stage 1 limitations: eager binding only (no PLT lazy resolver), no symbol
 * versioning, no GNU hash, minimal PT_TLS handling (static TLS block for the
 * main executable only, no __tls_get_addr), and a fixed /lib search path.
 */

#include <stddef.h>
#include <stdint.h>

#define SYS_read 0
#define SYS_write 1
#define SYS_open 2
#define SYS_close 3
#define SYS_fstat 5
#define SYS_lseek 8
#define SYS_mmap 9
#define SYS_mprotect 10
#define SYS_munmap 11
#define SYS_exit 60
#define SYS_arch_prctl 158

#define ARCH_SET_FS 0x1002

#define O_RDONLY 0

#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4

#define MAP_PRIVATE 0x02
#define MAP_ANONYMOUS 0x20

#define AT_NULL 0
#define AT_PHDR 3
#define AT_PHENT 4
#define AT_PHNUM 5
#define AT_PAGESZ 6
#define AT_BASE 7
#define AT_ENTRY 9

#define PT_NULL 0
#define PT_LOAD 1
#define PT_DYNAMIC 2
#define PT_INTERP 3
#define PT_PHDR 6
#define PT_TLS 7
#define PT_GNU_RELRO 0x6474e552

#define DT_NULL 0
#define DT_NEEDED 1
#define DT_HASH 4
#define DT_STRTAB 5
#define DT_SYMTAB 6
#define DT_RELA 7
#define DT_RELASZ 8
#define DT_RELAENT 9
#define DT_STRSZ 10
#define DT_SYMENT 11
#define DT_REL 17
#define DT_RELSZ 18
#define DT_RELENT 19
#define DT_JMPREL 23
#define DT_PLTRELSZ 2
#define DT_PLTREL 20
#define DT_GNU_HASH 0x6ffffef5

#define R_X86_64_NONE 0
#define R_X86_64_64 1
#define R_X86_64_GLOB_DAT 6
#define R_X86_64_JUMP_SLOT 7
#define R_X86_64_RELATIVE 8
#define R_X86_64_DTPMOD64 16
#define R_X86_64_DTPOFF64 17
#define R_X86_64_TPOFF64 18

#define EI_NIDENT 16

typedef uint64_t elf64_addr;
typedef uint64_t elf64_off;
typedef uint16_t elf64_half;
typedef uint32_t elf64_word;
typedef int32_t elf64_sword;
typedef uint64_t elf64_xword;
typedef int64_t elf64_sxword;

typedef struct {
  unsigned char e_ident[EI_NIDENT];
  elf64_half e_type;
  elf64_half e_machine;
  elf64_word e_version;
  elf64_addr e_entry;
  elf64_off e_phoff;
  elf64_off e_shoff;
  elf64_word e_flags;
  elf64_half e_ehsize;
  elf64_half e_phentsize;
  elf64_half e_phnum;
  elf64_half e_shentsize;
  elf64_half e_shnum;
  elf64_half e_shstrndx;
} elf64_ehdr;

typedef struct {
  elf64_word p_type;
  elf64_word p_flags;
  elf64_off p_offset;
  elf64_addr p_vaddr;
  elf64_addr p_paddr;
  elf64_xword p_filesz;
  elf64_xword p_memsz;
  elf64_xword p_align;
} elf64_phdr;

typedef struct {
  elf64_sxword d_tag;
  union {
    elf64_xword d_val;
    elf64_addr d_ptr;
  } d_un;
} elf64_dyn;

typedef struct {
  elf64_word st_name;
  unsigned char st_info;
  unsigned char st_other;
  elf64_half st_shndx;
  elf64_addr st_value;
  elf64_xword st_size;
} elf64_sym;

typedef struct {
  elf64_addr r_offset;
  elf64_xword r_info;
  elf64_sxword r_addend;
} elf64_rela;

typedef struct {
  elf64_addr r_offset;
  elf64_xword r_info;
} elf64_rel;

struct dso {
  char name[64];
  const uint8_t *base;
  const elf64_phdr *phdr;
  size_t phnum;
  size_t phentsize;
  const elf64_dyn *dyn;
  const char *strtab;
  const elf64_sym *symtab;
  size_t sym_count;
  uintptr_t load_bias;
  uintptr_t tls_addr;
  size_t tls_size;
  size_t tls_memsz;
  size_t tls_align;
};

struct linux_stat {
  uint64_t st_dev;
  uint64_t st_ino;
  uint64_t st_nlink;
  uint32_t st_mode;
  uint32_t st_uid;
  uint32_t st_gid;
  uint32_t pad0;
  uint64_t st_rdev;
  int64_t st_size;
  int64_t st_blksize;
  int64_t st_blocks;
  uint64_t st_atime;
  uint64_t st_atime_nsec;
  uint64_t st_mtime;
  uint64_t st_mtime_nsec;
  uint64_t st_ctime;
  uint64_t st_ctime_nsec;
  int64_t reserved[3];
};

static long ld_syscall6(long n, long a1, long a2, long a3, long a4, long a5,
                        long a6) {
  long ret;

  register long r10 asm("r10") = a4;
  register long r8 asm("r8") = a5;
  register long r9 asm("r9") = a6;
  asm volatile("syscall"
               : "=a"(ret)
               : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9)
               : "rcx", "r11", "memory");
  return ret;
}

static long ld_syscall3(long n, long a1, long a2, long a3) {
  return ld_syscall6(n, a1, a2, a3, 0, 0, 0);
}

static long ld_syscall2(long n, long a1, long a2) {
  return ld_syscall6(n, a1, a2, 0, 0, 0, 0);
}

static long ld_syscall1(long n, long a1) {
  return ld_syscall6(n, a1, 0, 0, 0, 0, 0);
}

static void ld_write(const char *msg) {
  size_t len = 0;

  while (msg[len] != '\0')
    len++;
  (void)ld_syscall3(SYS_write, 1, (long)msg, (long)len);
}
static void ld_fail(const char *msg) {
  ld_write("ld-atto: ");
  ld_write(msg);
  ld_write("\n");
  (void)ld_syscall1(SYS_exit, 127);
}

static int ld_streq(const char *a, const char *b) {
  while (*a != '\0' && *b != '\0') {
    if (*a != *b)
      return 0;
    a++;
    b++;
  }
  return *a == *b;
}

static void *ld_memset(void *dst, int c, size_t n) {
  uint8_t *p = (uint8_t *)dst;

  while (n-- > 0)
    *p++ = (uint8_t)c;
  return dst;
}

static void *ld_memcpy(void *dst, const void *src, size_t n) {
  uint8_t *d = (uint8_t *)dst;
  const uint8_t *s = (const uint8_t *)src;

  while (n-- > 0)
    *d++ = *s++;
  return dst;
}

static uintptr_t ld_align_down(uintptr_t v, uintptr_t a) {
  return v & ~(a - 1);
}

static uintptr_t ld_align_up(uintptr_t v, uintptr_t a) {
  return (v + a - 1) & ~(a - 1);
}

static void *ld_mmap(void *addr, size_t len, int prot, int flags, int fd,
                     long offset) {
  long ret =
      ld_syscall6(SYS_mmap, (long)addr, (long)len, prot, flags, fd, offset);

  if (ret < 0 && ret > -4096)
    return (void *)-1;
  return (void *)ret;
}

static int ld_munmap(void *addr, size_t len) {
  long ret = ld_syscall2(SYS_munmap, (long)addr, (long)len);

  return (int)ret;
}

static int ld_mprotect(void *addr, size_t len, int prot) {
  long ret = ld_syscall3(SYS_mprotect, (long)addr, (long)len, prot);

  return (int)ret;
}

static int ld_open(const char *path) {
  long ret = ld_syscall3(SYS_open, (long)path, O_RDONLY, 0);

  if (ret < 0)
    return -1;
  return (int)ret;
}

static int ld_close(int fd) {
  return (int)ld_syscall1(SYS_close, fd);
}

static int ld_fstat(int fd, struct linux_stat *st) {
  long ret = ld_syscall2(SYS_fstat, fd, (long)st);

  return (int)ret;
}

static const elf64_phdr *ld_phdr_at(const struct dso *dso, size_t i) {
  return (const elf64_phdr *)((const uint8_t *)dso->phdr + i * dso->phentsize);
}

/*
 * For objects we load ourselves, load_bias = (uintptr_t)base - min_vaddr.
 * Dynamic pointers in DT_* are virtual addresses; the actual address is
 * load_bias + vaddr.
 */
static uintptr_t ld_dyn_ptr(const struct dso *dso, elf64_addr addr) {
  return (uintptr_t)dso->load_bias + (uintptr_t)addr;
}

static size_t ld_gnu_hash_count(uintptr_t addr) {
  const uint32_t *hdr = (const uint32_t *)addr;
  uint32_t nbuckets = hdr[0];
  uint32_t symoffset = hdr[1];
  uint32_t bloom_size = hdr[2];
  const uint64_t *bloom = (const uint64_t *)(hdr + 4);
  const uint32_t *buckets = (const uint32_t *)(bloom + bloom_size);
  const uint32_t *chains = buckets + nbuckets;
  uint32_t max = 0;
  uint32_t i;

  for (i = 0; i < nbuckets; i++) {
    uint32_t b = buckets[i];

    if (b < symoffset)
      continue;
    for (;;) {
      uint32_t h = chains[b - symoffset];

      if (b + 1 > max)
        max = b + 1;
      if ((h & 1u) != 0)
        break;
      b++;
    }
  }
  return (size_t)max;
}

static void ld_parse_dynamic(struct dso *dso) {
  size_t i;
  const elf64_dyn *dyn;
  uintptr_t hash_addr = 0;
  uintptr_t gnu_hash_addr = 0;

  dso->dyn = NULL;
  dso->strtab = NULL;
  dso->symtab = NULL;
  dso->sym_count = 0;
  dso->tls_addr = 0;
  dso->tls_size = 0;
  dso->tls_memsz = 0;
  dso->tls_align = 0;

  for (i = 0; i < dso->phnum; i++) {
    const elf64_phdr *ph = ld_phdr_at(dso, i);

    if (ph->p_type == PT_DYNAMIC)
      dso->dyn = (const elf64_dyn *)ld_dyn_ptr(dso, ph->p_vaddr);
    if (ph->p_type == PT_TLS) {
      dso->tls_addr = ld_dyn_ptr(dso, ph->p_vaddr);
      dso->tls_size = (size_t)ph->p_filesz;
      dso->tls_memsz = (size_t)ph->p_memsz;
      dso->tls_align = (size_t)ph->p_align;
    }
  }

  if (dso->dyn == NULL)
    return;

  for (dyn = dso->dyn; dyn->d_tag != DT_NULL; dyn++) {
    switch (dyn->d_tag) {
    case DT_STRTAB:
      dso->strtab = (const char *)ld_dyn_ptr(dso, dyn->d_un.d_ptr);
      break;
    case DT_SYMTAB:
      dso->symtab = (const elf64_sym *)ld_dyn_ptr(dso, dyn->d_un.d_ptr);
      break;
    case DT_HASH:
      hash_addr = ld_dyn_ptr(dso, dyn->d_un.d_ptr);
      break;
    case DT_GNU_HASH:
      gnu_hash_addr = ld_dyn_ptr(dso, dyn->d_un.d_ptr);
      break;
    default:
      break;
    }
  }

  if (gnu_hash_addr != 0)
    dso->sym_count = ld_gnu_hash_count(gnu_hash_addr);
  else if (hash_addr != 0) {
    const uint32_t *hash = (const uint32_t *)hash_addr;

    dso->sym_count = hash[1];
  }
}

static const char *ld_sym_name(const struct dso *dso, const elf64_sym *sym) {
  if (dso->strtab == NULL)
    return "";
  return dso->strtab + sym->st_name;
}

static const elf64_sym *ld_lookup_sym(const struct dso *dsos, size_t dso_count,
                                      const char *name,
                                      const struct dso **owner) {
  size_t di;

  if (name == NULL || name[0] == '\0')
    return NULL;
  for (di = 0; di < dso_count; di++) {
    const struct dso *dso = &dsos[di];
    size_t count = dso->sym_count;
    size_t i;

    if (dso->symtab == NULL || dso->strtab == NULL)
      continue;
    for (i = 0; i < count; i++) {
      const elf64_sym *sym = &dso->symtab[i];
      const char *sname;
      unsigned char bind;

      if (sym->st_name == 0)
        continue;
      if (sym->st_shndx == 0)
        continue; /* undefined */
      bind = sym->st_info >> 4;
      (void)bind;
      sname = ld_sym_name(dso, sym);
      if (ld_streq(sname, name)) {
        *owner = dso;
        return sym;
      }
    }
  }
  return NULL;
}
static int ld_prot_from_pflags(uint32_t pflags) {
  int prot = 0;

  if ((pflags & 1) != 0)
    prot |= PROT_EXEC;
  if ((pflags & 2) != 0)
    prot |= PROT_WRITE;
  if ((pflags & 4) != 0)
    prot |= PROT_READ;
  return prot;
}

static int ld_load_dso(const char *path, struct dso *out, uintptr_t page_size) {
  int fd;
  struct linux_stat st;
  void *file_map;
  const elf64_ehdr *eh;
  const elf64_phdr *phdrs;
  size_t i;
  uintptr_t min_vaddr = (uintptr_t)-1;
  uintptr_t max_vaddr = 0;
  size_t map_size;
  uint8_t *base;

  size_t nlen = 0;
  ld_memset(out, 0, sizeof(*out));
  while (path[nlen] != '\0' && nlen + 1 < sizeof(out->name)) {
    out->name[nlen] = path[nlen];
    nlen++;
  }
  out->name[nlen] = '\0';

  fd = ld_open(path);
  if (fd < 0) {
    ld_write("ld-atto: cannot open ");
    ld_write(path);
    ld_write("\n");
    return -1;
  }
  if (ld_fstat(fd, &st) < 0 || st.st_size <= 0) {
    ld_close(fd);
    ld_fail("fstat failed");
  }

  file_map = ld_mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  if (file_map == (void *)-1) {
    ld_close(fd);
    ld_fail("mmap file failed");
  }

  eh = (const elf64_ehdr *)file_map;
  if (eh->e_ident[0] != 0x7f || eh->e_ident[1] != 'E' ||
      eh->e_ident[2] != 'L' || eh->e_ident[3] != 'F') {
    ld_fail("bad ELF magic");
  }
  if (eh->e_phentsize < sizeof(elf64_phdr) || eh->e_phnum == 0)
    ld_fail("bad ELF phdrs");

  phdrs = (const elf64_phdr *)((const uint8_t *)file_map + eh->e_phoff);
  for (i = 0; i < eh->e_phnum; i++) {
    const elf64_phdr *ph =
        (const elf64_phdr *)((const uint8_t *)phdrs + i * eh->e_phentsize);

    if (ph->p_type != PT_LOAD)
      continue;
    if ((uintptr_t)ph->p_vaddr < min_vaddr)
      min_vaddr = (uintptr_t)ph->p_vaddr;
    if ((uintptr_t)ph->p_vaddr + (uintptr_t)ph->p_memsz > max_vaddr)
      max_vaddr = (uintptr_t)ph->p_vaddr + (uintptr_t)ph->p_memsz;
  }
  if (max_vaddr <= min_vaddr)
    ld_fail("no PT_LOAD");

  min_vaddr = ld_align_down(min_vaddr, page_size);
  max_vaddr = ld_align_up(max_vaddr, page_size);
  map_size = (size_t)(max_vaddr - min_vaddr);

  base = (uint8_t *)ld_mmap(NULL, map_size, PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (base == (uint8_t *)-1)
    ld_fail("mmap dso failed");

  for (i = 0; i < eh->e_phnum; i++) {
    const elf64_phdr *ph =
        (const elf64_phdr *)((const uint8_t *)phdrs + i * eh->e_phentsize);
    uintptr_t dest;
    size_t filesz;
    size_t memsz;

    if (ph->p_type != PT_LOAD)
      continue;
    dest = (uintptr_t)base + ((uintptr_t)ph->p_vaddr - min_vaddr);
    filesz = (size_t)ph->p_filesz;
    memsz = (size_t)ph->p_memsz;
    if (ph->p_offset + ph->p_filesz > (uint64_t)st.st_size)
      ld_fail("segment past EOF");
    ld_memcpy((void *)dest, (const uint8_t *)file_map + ph->p_offset, filesz);
    if (memsz > filesz)
      ld_memset((void *)(dest + filesz), 0, memsz - filesz);
  }

  out->base = base;
  out->phdr =
      (const elf64_phdr *)(base + ((uintptr_t)phdrs[0].p_vaddr - min_vaddr));
  /* phdr pointer will be fixed below by searching for phdr table location */
  out->phnum = eh->e_phnum;
  out->phentsize = eh->e_phentsize;
  out->load_bias = (uintptr_t)base - min_vaddr;

  /* Find actual phdrs in mapped memory. */
  for (i = 0; i < eh->e_phnum; i++) {
    const elf64_phdr *ph =
        (const elf64_phdr *)((const uint8_t *)phdrs + i * eh->e_phentsize);
    uint64_t off;

    if (ph->p_type != PT_LOAD)
      continue;
    if (eh->e_phoff < ph->p_offset)
      continue;
    off = eh->e_phoff - ph->p_offset;
    if (off + (uint64_t)eh->e_phentsize * eh->e_phnum > ph->p_filesz)
      continue;
    out->phdr =
        (const elf64_phdr *)((uintptr_t)base +
                             ((uintptr_t)ph->p_vaddr - min_vaddr) + off);
    break;
  }

  ld_parse_dynamic(out);

  /* Apply segment protections. */
  for (i = 0; i < eh->e_phnum; i++) {
    const elf64_phdr *ph =
        (const elf64_phdr *)((const uint8_t *)phdrs + i * eh->e_phentsize);
    uintptr_t seg_start;
    uintptr_t seg_end;
    int prot;

    if (ph->p_type != PT_LOAD)
      continue;
    seg_start = ld_align_down(
        (uintptr_t)base + ((uintptr_t)ph->p_vaddr - min_vaddr), page_size);
    seg_end =
        ld_align_up((uintptr_t)base + ((uintptr_t)ph->p_vaddr - min_vaddr) +
                        (uintptr_t)ph->p_memsz,
                    page_size);
    prot = ld_prot_from_pflags(ph->p_flags);
    if (prot == 0)
      prot = PROT_READ;
    if (ld_mprotect((void *)seg_start, (size_t)(seg_end - seg_start), prot) !=
        0)
      ld_fail("mprotect failed");
  }

  (void)ld_munmap(file_map, (size_t)st.st_size);
  ld_close(fd);
  return 0;
}
static void ld_init_main_dso(struct dso *out, const elf64_phdr *phdr,
                             size_t phnum, size_t phentsize) {
  size_t i;
  uintptr_t min_vaddr = (uintptr_t)-1;
  int found = 0;

  ld_memset(out, 0, sizeof(*out));
  out->name[0] = '<';
  out->name[1] = 'm';
  out->name[2] = 'a';
  out->name[3] = 'i';
  out->name[4] = 'n';
  out->name[5] = '>';
  out->name[6] = '\0';
  out->phdr = phdr;
  out->phnum = phnum;
  out->phentsize = phentsize;

  for (i = 0; i < phnum; i++) {
    const elf64_phdr *ph =
        (const elf64_phdr *)((const uint8_t *)phdr + i * phentsize);

    if (ph->p_type != PT_LOAD)
      continue;
    if ((uintptr_t)ph->p_vaddr < min_vaddr)
      min_vaddr = (uintptr_t)ph->p_vaddr;
    found = 1;
  }
  if (!found)
    ld_fail("main has no PT_LOAD");

  for (i = 0; i < phnum; i++) {
    const elf64_phdr *ph =
        (const elf64_phdr *)((const uint8_t *)phdr + i * phentsize);

    if (ph->p_type == PT_PHDR) {
      out->load_bias = (uintptr_t)phdr - (uintptr_t)ph->p_vaddr;
      ld_parse_dynamic(out);
      return;
    }
  }

  for (i = 0; i < phnum; i++) {
    const elf64_phdr *ph =
        (const elf64_phdr *)((const uint8_t *)phdr + i * phentsize);
    uintptr_t phdr_addr = (uintptr_t)phdr;
    uintptr_t off;

    if (ph->p_type != PT_LOAD || ph->p_offset != 0)
      continue;
    for (off = 0x40; off <= 0x400; off += 8) {
      uintptr_t candidate = phdr_addr - (uintptr_t)ph->p_vaddr - off;
      const unsigned char *eh =
          (const unsigned char *)(candidate + ph->p_vaddr);

      if (eh[0] == 0x7f && eh[1] == 'E' && eh[2] == 'L' && eh[3] == 'F') {
        const elf64_ehdr *hdr = (const elf64_ehdr *)eh;

        if ((uintptr_t)hdr->e_phoff == off && hdr->e_phentsize == phentsize &&
            hdr->e_phnum == phnum) {
          out->load_bias = candidate;
          ld_parse_dynamic(out);
          return;
        }
      }
    }
  }

  out->load_bias = 0;
  ld_parse_dynamic(out);
}

static uintptr_t ld_sym_value(const struct dso *dso, const elf64_sym *sym) {
  return (uintptr_t)dso->load_bias + (uintptr_t)sym->st_value;
}

static void ld_apply_rela(const struct dso *dso, const elf64_rela *rela,
                          size_t count, const struct dso *dsos,
                          size_t dso_count) {
  size_t i;

  for (i = 0; i < count; i++) {
    uint32_t type = (uint32_t)(rela[i].r_info & 0xffffffffu);
    uint32_t symi = (uint32_t)(rela[i].r_info >> 32);
    uintptr_t *where = (uintptr_t *)ld_dyn_ptr(dso, rela[i].r_offset);
    uintptr_t value = 0;

    switch (type) {
    case R_X86_64_NONE:
      break;
    case R_X86_64_RELATIVE:
      *where = (uintptr_t)dso->load_bias + (uintptr_t)rela[i].r_addend;
      break;
    case R_X86_64_64:
    case R_X86_64_GLOB_DAT:
    case R_X86_64_JUMP_SLOT: {
      const elf64_sym *sym;
      const char *name;
      const struct dso *owner = NULL;
      const elf64_sym *def = NULL;

      if (dso->symtab == NULL)
        ld_fail("relocation needs symtab");
      sym = &dso->symtab[symi];
      name = ld_sym_name(dso, sym);

      if (sym->st_shndx != 0) {
        def = sym;
        owner = dso;
      } else {
        def = ld_lookup_sym(dsos, dso_count, name, &owner);
      }
      if (def == NULL) {
        unsigned char bind = sym->st_info >> 4;

        if (bind == 2)
          value = 0;
        else {
          ld_write("ld-atto: undefined symbol: ");
          ld_write(name);
          ld_write("\n");
          ld_fail("undefined symbol");
        }
      } else {
        value = ld_sym_value(owner, def);
      }
      *where = value + (uintptr_t)rela[i].r_addend;
      break;
    }
    case R_X86_64_DTPMOD64:
      *where = 1;
      break;
    case R_X86_64_DTPOFF64: {
      const elf64_sym *sym = &dso->symtab[symi];

      if (sym->st_shndx == 0)
        *where = 0;
      else
        *where = (uintptr_t)sym->st_value + (uintptr_t)rela[i].r_addend;
      break;
    }
    case R_X86_64_TPOFF64: {
      const elf64_sym *sym = &dso->symtab[symi];
      size_t tls_size = dso->tls_memsz;

      if (dso->tls_align > 1)
        tls_size = (tls_size + dso->tls_align - 1) & ~(dso->tls_align - 1);
      if (sym->st_shndx == 0)
        *where = 0;
      else
        *where =
            (uintptr_t)sym->st_value + (uintptr_t)rela[i].r_addend - tls_size;
      break;
    }
    default:
      ld_write("ld-atto: unsupported relocation\n");
      ld_fail("unsupported relocation");
    }
  }
}

static void ld_relocate(struct dso *dso, const struct dso *dsos,
                        size_t dso_count) {
  const elf64_dyn *dyn;
  const elf64_rela *rela = NULL;
  size_t relasz = 0;
  size_t relaent = sizeof(elf64_rela);
  const elf64_rela *jmprel = NULL;
  size_t pltrelsz = 0;
  int pltrel = DT_RELA;

  if (dso->dyn == NULL)
    return;

  for (dyn = dso->dyn; dyn->d_tag != DT_NULL; dyn++) {
    switch (dyn->d_tag) {
    case DT_RELA:
      rela = (const elf64_rela *)ld_dyn_ptr(dso, dyn->d_un.d_ptr);
      break;
    case DT_RELASZ:
      relasz = (size_t)dyn->d_un.d_val;
      break;
    case DT_RELAENT:
      relaent = (size_t)dyn->d_un.d_val;
      break;
    case DT_JMPREL:
      jmprel = (const elf64_rela *)ld_dyn_ptr(dso, dyn->d_un.d_ptr);
      break;
    case DT_PLTRELSZ:
      pltrelsz = (size_t)dyn->d_un.d_val;
      break;
    case DT_PLTREL:
      pltrel = (int)dyn->d_un.d_val;
      break;
    default:
      break;
    }
  }

  if (rela != NULL && relasz > 0)
    ld_apply_rela(dso, rela, relasz / relaent, dsos, dso_count);
  if (jmprel != NULL && pltrelsz > 0) {
    if (pltrel == DT_RELA)
      ld_apply_rela(dso, jmprel, pltrelsz / sizeof(elf64_rela), dsos,
                    dso_count);
  }
}

static void ld_apply_relro(const struct dso *dso, uintptr_t page_size) {
  size_t i;

  for (i = 0; i < dso->phnum; i++) {
    const elf64_phdr *ph = ld_phdr_at(dso, i);
    uintptr_t start;
    uintptr_t end;
    uintptr_t addr;

    if (ph->p_type != PT_GNU_RELRO)
      continue;
    addr = ld_dyn_ptr(dso, ph->p_vaddr);
    start = ld_align_down(addr, page_size);
    end = ld_align_up(addr + (uintptr_t)ph->p_memsz, page_size);
    if (end > start)
      (void)ld_mprotect((void *)start, (size_t)(end - start),
                        1 /* PROT_READ */);
    ld_write("relro: protected\n");
  }
}

static void ld_setup_tls(const struct dso *main_dso, uintptr_t page_size) {
  size_t memsz;
  size_t align;
  size_t total;
  uint8_t *block;
  uintptr_t tls_base;

  if (main_dso->tls_memsz == 0)
    return;

  memsz = main_dso->tls_memsz;
  align = main_dso->tls_align;
  if (align < 16)
    align = 16;
  total = (memsz + align - 1) & ~(align - 1);
  total += 16; /* room for TP */

  block = (uint8_t *)ld_mmap(NULL, total, PROT_READ | PROT_WRITE,
                             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (block == (uint8_t *)-1)
    ld_fail("TLS mmap failed");

  ld_memset(block, 0, total);
  if (main_dso->tls_size > 0)
    ld_memcpy(block, (void *)main_dso->tls_addr, main_dso->tls_size);

  /* x86_64 TLS ABI variant II: %fs:0 points to TP; TLS block is below TP. */
  tls_base = (uintptr_t)block + ((memsz + align - 1) & ~(align - 1));
  *((uintptr_t *)tls_base) = tls_base;
  if (ld_syscall2(SYS_arch_prctl, ARCH_SET_FS, (long)tls_base) != 0)
    ld_fail("ARCH_SET_FS failed");
  (void)page_size;
}
static void ld_build_path(char *out, size_t out_size, const char *dir,
                          const char *name) {
  size_t i = 0;
  size_t j = 0;

  while (dir[i] != '\0' && i + 1 < out_size)
    out[i] = dir[i], i++;
  if (i > 0 && out[i - 1] != '/' && i + 1 < out_size)
    out[i++] = '/';
  while (name[j] != '\0' && i + 1 < out_size)
    out[i++] = name[j++];
  out[i] = '\0';
}

static const char *ld_basename(const char *name) {
  const char *base = name;

  while (*name != '\0') {
    if (*name == '/')
      base = name + 1;
    name++;
  }
  return base;
}

void ldso_main(uint64_t *sp) {
  uint64_t argc;
  uint64_t *argv;
  uint64_t *envp;
  uint64_t *auxp;
  uintptr_t at_phdr = 0;
  uintptr_t at_phent = 0;
  uintptr_t at_phnum = 0;
  uintptr_t at_entry = 0;
  uintptr_t at_pagesz = 4096;
  struct dso dsos[8];
  size_t dso_count = 0;
  struct dso *main_dso;
  size_t i;
  const elf64_dyn *dyn;

  argc = sp[0];
  argv = &sp[1];
  envp = argv + argc + 1;
  auxp = envp;
  while (*auxp != 0)
    auxp++;
  auxp++;

  for (i = 0; auxp[i] != AT_NULL; i += 2) {
    uint64_t type = auxp[i];
    uint64_t val = auxp[i + 1];

    if (type == AT_PHDR)
      at_phdr = (uintptr_t)val;
    else if (type == AT_PHENT)
      at_phent = (uintptr_t)val;
    else if (type == AT_PHNUM)
      at_phnum = (uintptr_t)val;
    else if (type == AT_ENTRY)
      at_entry = (uintptr_t)val;
    else if (type == AT_PAGESZ)
      at_pagesz = (uintptr_t)val;
  }

  if (at_phdr == 0 || at_phnum == 0 || at_phent == 0 || at_entry == 0)
    ld_fail("missing auxv");

  ld_write("ld-atto: loading\n");

  if (dso_count >= 8)
    ld_fail("too many DSOs");
  main_dso = &dsos[dso_count++];
  ld_init_main_dso(main_dso, (const elf64_phdr *)at_phdr, (size_t)at_phnum,
                   (size_t)at_phent);

  /* Load DT_NEEDED dependencies (one level). */
  if (main_dso->dyn != NULL) {
    for (dyn = main_dso->dyn; dyn->d_tag != DT_NULL; dyn++) {
      const char *name;
      char path[128];
      size_t j;
      int found = 0;

      if (dyn->d_tag != DT_NEEDED)
        continue;
      if (main_dso->strtab == NULL)
        ld_fail("DT_NEEDED without strtab");
      name = main_dso->strtab + dyn->d_un.d_val;
      for (j = 0; j < dso_count; j++) {
        if (ld_streq(ld_basename(dsos[j].name), ld_basename(name))) {
          found = 1;
          break;
        }
      }
      if (found)
        continue;
      if (dso_count >= 8)
        ld_fail("too many DSOs");
      ld_build_path(path, sizeof(path), "/lib", name);
      ld_write("ld-atto: needed ");
      ld_write(name);
      ld_write("\n");
      if (ld_load_dso(path, &dsos[dso_count], at_pagesz) != 0)
        ld_fail("failed to load DSO");
      dso_count++;
    }
  }

  /* Relocate dependencies first, then main. */
  for (i = 1; i < dso_count; i++)
    ld_relocate(&dsos[i], dsos, dso_count);
  ld_relocate(main_dso, dsos, dso_count);

  /* BIND_NOW is enforced by eager relocation above. */
  ld_write("bindnow: eager\n");

  ld_setup_tls(main_dso, at_pagesz);

  for (i = 0; i < dso_count; i++)
    ld_apply_relro(&dsos[i], at_pagesz);

  ld_write("ld-atto: jump\n");

  {
    void (*entry)(void) = (void (*)(void))at_entry;

    /* Restore stack pointer for the program? We entered with sp passed in.
     * The kernel set up the original stack; we must jump with that stack.
     * Our _start saved original sp in rdi and aligned rsp for call, but we
     * need to jump with the original ABI state. */
    (void)entry;
  }

  /* Jump to entry with original stack. */
  __asm__ volatile("mov %0, %%rsp\n"
                   "xor %%rbp, %%rbp\n"
                   "jmp *%1\n"
                   :
                   : "r"(sp), "r"(at_entry)
                   : "memory");
  __builtin_unreachable();
}
