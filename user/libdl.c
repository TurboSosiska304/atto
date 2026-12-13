/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Minimal dlopen/dlsym/dlclose for ld-atto-loaded programs.
 *
 * Limitations: no constructors/destructors, no TLS, no dependency loading,
 * no symbol versioning, no thread safety, dlclose is refcount-only and does
 * not unmap (documented). Works with ET_DYN plugins built in-tree.
 */

#include <stddef.h>
#include <stdint.h>

#define SYS_read 0
#define SYS_write 1
#define SYS_open 2
#define SYS_close 3
#define SYS_fstat 5
#define SYS_mmap 9
#define SYS_mprotect 10
#define SYS_exit 60

#define O_RDONLY 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_PRIVATE 0x02
#define MAP_ANONYMOUS 0x20

#define PT_LOAD 1
#define PT_DYNAMIC 2

#define DT_NULL 0
#define DT_STRTAB 5
#define DT_SYMTAB 6
#define DT_RELA 7
#define DT_RELASZ 8
#define DT_RELAENT 9
#define DT_JMPREL 23
#define DT_PLTRELSZ 2
#define DT_PLTREL 20

#define R_X86_64_NONE 0
#define R_X86_64_64 1
#define R_X86_64_GLOB_DAT 6
#define R_X86_64_JUMP_SLOT 7
#define R_X86_64_RELATIVE 8

typedef struct {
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
} Ehdr;

typedef struct {
  uint32_t p_type;
  uint32_t p_flags;
  uint64_t p_offset;
  uint64_t p_vaddr;
  uint64_t p_paddr;
  uint64_t p_filesz;
  uint64_t p_memsz;
  uint64_t p_align;
} Phdr;

typedef struct {
  int64_t d_tag;
  union {
    uint64_t d_val;
    uint64_t d_ptr;
  } d_un;
} Dyn;

typedef struct {
  uint32_t st_name;
  unsigned char st_info;
  unsigned char st_other;
  uint16_t st_shndx;
  uint64_t st_value;
  uint64_t st_size;
} Sym;

typedef struct {
  uint64_t r_offset;
  uint64_t r_info;
  int64_t r_addend;
} Rela;

struct dl_handle {
  uint8_t *base;
  size_t map_size;
  uintptr_t load_bias;
  const Phdr *phdr;
  size_t phnum;
  size_t phentsize;
  const Dyn *dyn;
  const char *strtab;
  const Sym *symtab;
  size_t sym_count;
  int refcount;
};

static struct dl_handle g_handles[8];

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

static long sysc6(long n, long a1, long a2, long a3, long a4, long a5,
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
static long sysc3(long n, long a1, long a2, long a3) {
  return sysc6(n, a1, a2, a3, 0, 0, 0);
}
static long sysc2(long n, long a1, long a2) {
  return sysc6(n, a1, a2, 0, 0, 0, 0);
}
static long sysc1(long n, long a1) {
  return sysc6(n, a1, 0, 0, 0, 0, 0);
}

static void *mm(void *addr, size_t len, int prot, int flags, int fd, long off) {
  long r = sysc6(SYS_mmap, (long)addr, (long)len, prot, flags, fd, off);
  if (r < 0 && r > -4096)
    return (void *)-1;
  return (void *)r;
}

static void copy8(void *dst, const void *src, size_t n) {
  uint8_t *d = (uint8_t *)dst;
  const uint8_t *s = (const uint8_t *)src;
  while (n--)
    *d++ = *s++;
}
static void zero8(void *dst, size_t n) {
  uint8_t *d = (uint8_t *)dst;
  while (n--)
    *d++ = 0;
}
static int streq(const char *a, const char *b) {
  while (*a && *b) {
    if (*a != *b)
      return 0;
    a++;
    b++;
  }
  return *a == *b;
}
static uintptr_t align_down(uintptr_t v, uintptr_t a) {
  return v & ~(a - 1);
}
static uintptr_t align_up(uintptr_t v, uintptr_t a) {
  return (v + a - 1) & ~(a - 1);
}
static size_t gnu_hash_count(uintptr_t addr) {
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

static void parse_dynamic(struct dl_handle *h) {
  size_t i;
  const Dyn *d;
  uintptr_t gnu = 0;
  uintptr_t sysv = 0;

  h->dyn = NULL;
  h->strtab = NULL;
  h->symtab = NULL;
  h->sym_count = 0;
  for (i = 0; i < h->phnum; i++) {
    const Phdr *ph =
        (const Phdr *)((const uint8_t *)h->phdr + i * h->phentsize);
    if (ph->p_type == PT_DYNAMIC)
      h->dyn = (const Dyn *)(h->load_bias + (uintptr_t)ph->p_vaddr);
  }
  if (h->dyn == NULL)
    return;
  for (d = h->dyn; d->d_tag != DT_NULL; d++) {
    if (d->d_tag == DT_STRTAB)
      h->strtab = (const char *)(h->load_bias + (uintptr_t)d->d_un.d_ptr);
    else if (d->d_tag == DT_SYMTAB)
      h->symtab = (const Sym *)(h->load_bias + (uintptr_t)d->d_un.d_ptr);
    else if (d->d_tag == 4 /* DT_HASH */)
      sysv = h->load_bias + (uintptr_t)d->d_un.d_ptr;
    else if (d->d_tag == 0x6ffffef5 /* DT_GNU_HASH */)
      gnu = h->load_bias + (uintptr_t)d->d_un.d_ptr;
  }
  if (gnu != 0)
    h->sym_count = gnu_hash_count(gnu);
  else if (sysv != 0)
    h->sym_count = ((const uint32_t *)sysv)[1];
}

static void apply_rela(struct dl_handle *h, const Rela *rela, size_t count) {
  size_t i;
  for (i = 0; i < count; i++) {
    uint32_t type = (uint32_t)(rela[i].r_info & 0xffffffffu);
    uint32_t symi = (uint32_t)(rela[i].r_info >> 32);
    uint64_t *where = (uint64_t *)(h->load_bias + (uintptr_t)rela[i].r_offset);
    if (type == R_X86_64_NONE)
      continue;
    if (type == R_X86_64_RELATIVE) {
      *where = (uint64_t)h->load_bias + (uint64_t)rela[i].r_addend;
      continue;
    }
    if (type == R_X86_64_64 || type == R_X86_64_GLOB_DAT ||
        type == R_X86_64_JUMP_SLOT) {
      const Sym *sym = &h->symtab[symi];
      uint64_t val = 0;
      if (sym->st_shndx != 0)
        val = (uint64_t)h->load_bias + sym->st_value;
      *where = val + (uint64_t)rela[i].r_addend;
      continue;
    }
  }
}

static void relocate(struct dl_handle *h) {
  const Dyn *d;
  const Rela *rela = NULL;
  size_t relasz = 0;
  size_t relaent = sizeof(Rela);
  const Rela *jmprel = NULL;
  size_t pltrelsz = 0;
  if (h->dyn == NULL)
    return;
  for (d = h->dyn; d->d_tag != DT_NULL; d++) {
    if (d->d_tag == DT_RELA)
      rela = (const Rela *)(h->load_bias + (uintptr_t)d->d_un.d_ptr);
    else if (d->d_tag == DT_RELASZ)
      relasz = (size_t)d->d_un.d_val;
    else if (d->d_tag == DT_RELAENT)
      relaent = (size_t)d->d_un.d_val;
    else if (d->d_tag == DT_JMPREL)
      jmprel = (const Rela *)(h->load_bias + (uintptr_t)d->d_un.d_ptr);
    else if (d->d_tag == DT_PLTRELSZ)
      pltrelsz = (size_t)d->d_un.d_val;
  }
  if (rela && relasz)
    apply_rela(h, rela, relasz / relaent);
  if (jmprel && pltrelsz)
    apply_rela(h, jmprel, pltrelsz / sizeof(Rela));
}
static struct dl_handle *alloc_handle(void) {
  size_t i;
  for (i = 0; i < 8; i++) {
    if (g_handles[i].refcount == 0) {
      zero8(&g_handles[i], sizeof(g_handles[i]));
      g_handles[i].refcount = 1;
      return &g_handles[i];
    }
  }
  return NULL;
}

void *dlopen(const char *path, int mode) {
  struct dl_handle *h;
  int fd;
  struct linux_stat st;
  void *file_map;
  const Ehdr *eh;
  const Phdr *phdrs;
  size_t i;
  uintptr_t min_v = (uintptr_t)-1;
  uintptr_t max_v = 0;
  size_t map_size;
  uint8_t *base;
  uintptr_t page = 4096;

  (void)mode;
  if (path == NULL)
    return NULL;
  h = alloc_handle();
  if (h == NULL)
    return NULL;
  fd = (int)sysc3(SYS_open, (long)path, O_RDONLY, 0);
  if (fd < 0) {
    h->refcount = 0;
    return NULL;
  }
  if (sysc2(SYS_fstat, fd, (long)&st) < 0 || st.st_size <= 0) {
    sysc1(SYS_close, fd);
    h->refcount = 0;
    return NULL;
  }
  file_map = mm(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  if (file_map == (void *)-1) {
    sysc1(SYS_close, fd);
    h->refcount = 0;
    return NULL;
  }
  eh = (const Ehdr *)file_map;
  if (eh->e_ident[0] != 0x7f || eh->e_ident[1] != 'E' ||
      eh->e_ident[2] != 'L' || eh->e_ident[3] != 'F' ||
      eh->e_phentsize < sizeof(Phdr) || eh->e_phnum == 0) {
    sysc1(SYS_close, fd);
    h->refcount = 0;
    return NULL;
  }
  phdrs = (const Phdr *)((const uint8_t *)file_map + eh->e_phoff);
  for (i = 0; i < eh->e_phnum; i++) {
    const Phdr *ph =
        (const Phdr *)((const uint8_t *)phdrs + i * eh->e_phentsize);
    if (ph->p_type != PT_LOAD)
      continue;
    if ((uintptr_t)ph->p_vaddr < min_v)
      min_v = (uintptr_t)ph->p_vaddr;
    if ((uintptr_t)ph->p_vaddr + (uintptr_t)ph->p_memsz > max_v)
      max_v = (uintptr_t)ph->p_vaddr + (uintptr_t)ph->p_memsz;
  }
  if (max_v <= min_v) {
    sysc1(SYS_close, fd);
    h->refcount = 0;
    return NULL;
  }
  min_v = align_down(min_v, page);
  max_v = align_up(max_v, page);
  map_size = (size_t)(max_v - min_v);
  base = (uint8_t *)mm(NULL, map_size, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (base == (uint8_t *)-1) {
    sysc1(SYS_close, fd);
    h->refcount = 0;
    return NULL;
  }
  for (i = 0; i < eh->e_phnum; i++) {
    const Phdr *ph =
        (const Phdr *)((const uint8_t *)phdrs + i * eh->e_phentsize);
    uintptr_t dest;
    if (ph->p_type != PT_LOAD)
      continue;
    dest = (uintptr_t)base + ((uintptr_t)ph->p_vaddr - min_v);
    copy8((void *)dest, (const uint8_t *)file_map + ph->p_offset,
          (size_t)ph->p_filesz);
    if (ph->p_memsz > ph->p_filesz)
      zero8((void *)(dest + (uintptr_t)ph->p_filesz),
            (size_t)(ph->p_memsz - ph->p_filesz));
  }
  h->base = base;
  h->map_size = map_size;
  h->load_bias = (uintptr_t)base - min_v;
  h->phentsize = eh->e_phentsize;
  h->phnum = eh->e_phnum;
  h->phdr = NULL;
  for (i = 0; i < eh->e_phnum; i++) {
    const Phdr *ph =
        (const Phdr *)((const uint8_t *)phdrs + i * eh->e_phentsize);
    uint64_t off;
    if (ph->p_type != PT_LOAD)
      continue;
    if (eh->e_phoff < ph->p_offset)
      continue;
    off = eh->e_phoff - ph->p_offset;
    if (off + (uint64_t)eh->e_phentsize * eh->e_phnum <= ph->p_filesz) {
      h->phdr =
          (const Phdr *)((uintptr_t)base + ((uintptr_t)ph->p_vaddr - min_v) +
                         (uintptr_t)off);
      break;
    }
  }
  if (h->phdr == NULL)
    h->phdr = (const Phdr *)(base + (eh->e_phoff));
  parse_dynamic(h);
  relocate(h);
  for (i = 0; i < eh->e_phnum; i++) {
    const Phdr *ph =
        (const Phdr *)((const uint8_t *)phdrs + i * eh->e_phentsize);
    uintptr_t seg_start, seg_end;
    int prot = 0;
    if (ph->p_type != PT_LOAD)
      continue;
    seg_start =
        align_down((uintptr_t)base + ((uintptr_t)ph->p_vaddr - min_v), page);
    seg_end = align_up((uintptr_t)base + ((uintptr_t)ph->p_vaddr - min_v) +
                           (uintptr_t)ph->p_memsz,
                       page);
    if (ph->p_flags & 4)
      prot |= PROT_READ;
    if (ph->p_flags & 2)
      prot |= PROT_WRITE;
    if (ph->p_flags & 1)
      prot |= PROT_EXEC;
    if (prot == 0)
      prot = PROT_READ;
    (void)sysc3(SYS_mprotect, (long)seg_start, (long)(seg_end - seg_start),
                prot);
  }
  /* GNU_RELRO: make RELRO range read-only after relocations. */
  {
    size_t j;
    for (j = 0; j < eh->e_phnum; j++) {
      const Phdr *ph =
          (const Phdr *)((const uint8_t *)phdrs + j * eh->e_phentsize);
      uintptr_t start, end;
      if (ph->p_type != 0x6474e552)
        continue;
      start = align_down(h->load_bias + (uintptr_t)ph->p_vaddr, page);
      end = align_up(
          h->load_bias + (uintptr_t)ph->p_vaddr + (uintptr_t)ph->p_memsz, page);
      if (end > start) {
        (void)sysc3(SYS_mprotect, (long)start, (long)(end - start), PROT_READ);
        (void)sysc3(SYS_write, 1, (long)"relro: protected\n", 18);
      }
    }
  }
  sysc1(SYS_close, fd);
  return h;
}

void *dlsym(void *handle, const char *name) {
  struct dl_handle *h = (struct dl_handle *)handle;
  size_t i;
  if (h == NULL || name == NULL || h->symtab == NULL || h->strtab == NULL)
    return NULL;
  for (i = 0; i < h->sym_count; i++) {
    const Sym *sym = &h->symtab[i];
    const char *sname;
    if (sym->st_name == 0 || sym->st_shndx == 0)
      continue;
    sname = h->strtab + sym->st_name;
    if (streq(sname, name))
      return (void *)(h->load_bias + (uintptr_t)sym->st_value);
  }
  return NULL;
}

int dlclose(void *handle) {
  struct dl_handle *h = (struct dl_handle *)handle;
  if (h == NULL)
    return -1;
  if (h->refcount > 0)
    h->refcount--;
  /* No munmap: documented limitation. */
  return 0;
}

char *dlerror(void) {
  return (char *)"dl error";
}
