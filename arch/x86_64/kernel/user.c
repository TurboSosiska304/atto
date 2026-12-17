/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/aslr.h>
#include <atto/page_ref.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/sched.h>
#include <atto/signal.h>
#include <atto/string.h>
#include <atto/user.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USER_STACK_TOP 0x0000000000800000ULL
#define USER_STACK_PAGES 32
#define USER_STACK_BASE (USER_STACK_TOP - USER_STACK_PAGES * ATTO_PAGE_SIZE)
#define USER_LIMIT 0x0000800000000000ULL

#define ELF_ET_EXEC 2
#define ELF_ET_DYN 3
#define ELF_EM_X86_64 62
#define ELF_PT_LOAD 1
#define ELF_PT_INTERP 3
#define ELF_PF_X 1
#define ELF_PF_W 2

#define USER_PIE_BASE 0x0000000000400000ULL
#define USER_INTERP_BASE 0x0000007f00000000ULL

struct elf64_ehdr {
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
} __attribute__((packed));

struct elf64_phdr {
  uint32_t p_type;
  uint32_t p_flags;
  uint64_t p_offset;
  uint64_t p_vaddr;
  uint64_t p_paddr;
  uint64_t p_filesz;
  uint64_t p_memsz;
  uint64_t p_align;
} __attribute__((packed));

static volatile bool init_exited;

static uint64_t align_down_page(uint64_t value) {
  return value & ~(ATTO_PAGE_SIZE - 1);
}

static uint64_t align_up_page(uint64_t value) {
  return (value + ATTO_PAGE_SIZE - 1) & ~(ATTO_PAGE_SIZE - 1);
}

static bool load_segment(uint64_t cr3, const uint8_t *image, size_t image_size,
                         const struct elf64_phdr *phdr, uint64_t bias) {
  uint64_t vaddr;
  uint64_t segment_end;
  uint64_t page_start;
  uint64_t page_end;
  uint64_t page;

  if (phdr->p_memsz == 0)
    return true;
  if (phdr->p_filesz > phdr->p_memsz)
    return false;
  if ((phdr->p_flags & (ELF_PF_X | ELF_PF_W)) == (ELF_PF_X | ELF_PF_W))
    return false;
  if (phdr->p_offset > image_size ||
      phdr->p_filesz > image_size - phdr->p_offset)
    return false;
  if (phdr->p_vaddr + phdr->p_memsz < phdr->p_vaddr)
    return false;
  if (bias + phdr->p_vaddr < bias)
    return false;

  vaddr = bias + phdr->p_vaddr;
  if (vaddr + phdr->p_memsz < vaddr)
    return false;

  segment_end = vaddr + phdr->p_memsz;
  if (segment_end > USER_LIMIT)
    return false;
  if (vaddr < USER_STACK_TOP && segment_end > USER_STACK_BASE)
    return false;

  page_start = align_down_page(vaddr);
  page_end = align_up_page(segment_end);

  for (page = page_start; page < page_end; page += ATTO_PAGE_SIZE) {
    uint64_t file_start = vaddr;
    uint64_t file_end = vaddr + phdr->p_filesz;
    uint64_t copy_start = page > file_start ? page : file_start;
    uint64_t copy_end =
        page + ATTO_PAGE_SIZE < file_end ? page + ATTO_PAGE_SIZE : file_end;
    uint64_t flags = PAGING_USER;
    uint64_t phys = phys_alloc_page();
    uint8_t *destination;

    if (phys == 0)
      return false;

    page_ref_set(phys, 1);
    destination = phys_to_virt(phys);
    memset(destination, 0, ATTO_PAGE_SIZE);

    if (copy_end > copy_start) {
      memcpy(destination + (copy_start - page),
             image + phdr->p_offset + (copy_start - vaddr),
             (size_t)(copy_end - copy_start));
    }

    if ((phdr->p_flags & ELF_PF_W) != 0)
      flags |= PAGING_WRITABLE;
    if ((phdr->p_flags & ELF_PF_X) == 0)
      flags |= PAGING_NO_EXECUTE;

    if (!paging_map_page_in(cr3, page, phys, flags))
      return false;
  }

  return true;
}

#define AT_NULL 0
#define AT_PHDR 3
#define AT_PHENT 4
#define AT_PHNUM 5
#define AT_PAGESZ 6
#define AT_BASE 7
#define AT_FLAGS 8
#define AT_ENTRY 9
#define AT_UID 11
#define AT_EUID 12
#define AT_GID 13
#define AT_EGID 14
#define AT_HWCAP 16
#define AT_CLKTCK 17
#define AT_SECURE 23
#define AT_RANDOM 25
#define AT_EXECFN 31

struct user_auxv_info {
  uint64_t phdr;
  uint64_t phent;
  uint64_t phnum;
  uint64_t entry;
  uint64_t base;
  uint64_t uid;
  uint64_t gid;
};

static bool build_stack(uint64_t cr3, uint64_t stack_phys, uint64_t stack_top,
                        const struct user_args *args,
                        const struct user_auxv_info *aux, uint64_t *stack) {
  uint8_t *stack_memory = phys_to_virt(stack_phys);
  size_t stack_size = USER_STACK_PAGES * ATTO_PAGE_SIZE;
  uint64_t stack_base = stack_top - USER_STACK_PAGES * ATTO_PAGE_SIZE;
  size_t stack_pointer = stack_size;
  uint64_t argument_offsets[USER_ARGS_MAX];
  uint64_t environment_offsets[USER_ARGS_MAX];
  uint64_t random_offset;
  uint64_t execfn_offset;
  uint64_t words;
  uint64_t *table;
  uint64_t auxv[40];
  size_t auxc = 0;
  int index;
  static const uint8_t random_bytes[16] = {0x42, 1, 2,  3,  4,  5,  6,  7,
                                           8,    9, 10, 11, 12, 13, 14, 15};

  for (index = 0; index < USER_STACK_PAGES; index++) {
    page_ref_set(stack_phys + index * ATTO_PAGE_SIZE, 1);
    if (!paging_map_page_in(cr3, stack_base + index * ATTO_PAGE_SIZE,
                            stack_phys + index * ATTO_PAGE_SIZE,
                            PAGING_USER | PAGING_WRITABLE | PAGING_NO_EXECUTE))
      return false;
  }

  if (stack_pointer < 16)
    return false;
  stack_pointer -= 16;
  memcpy(stack_memory + stack_pointer, random_bytes, 16);
  random_offset = stack_pointer;

  {
    const char *execfn = args->argc > 0 ? args->argv[0] : "/init";
    size_t length = strlen(execfn) + 1;

    if (length > stack_pointer)
      return false;
    stack_pointer -= length;
    memcpy(stack_memory + stack_pointer, execfn, length);
    execfn_offset = stack_pointer;
  }

  for (index = args->envc - 1; index >= 0; index--) {
    size_t length = strlen(args->envp[index]) + 1;

    if (length > stack_pointer)
      return false;
    stack_pointer -= length;
    memcpy(stack_memory + stack_pointer, args->envp[index], length);
    environment_offsets[index] = stack_pointer;
  }

  for (index = args->argc - 1; index >= 0; index--) {
    size_t length = strlen(args->argv[index]) + 1;

    if (length > stack_pointer)
      return false;
    stack_pointer -= length;
    memcpy(stack_memory + stack_pointer, args->argv[index], length);
    argument_offsets[index] = stack_pointer;
  }

  auxv[auxc++] = AT_PHDR;
  auxv[auxc++] = aux->phdr;
  auxv[auxc++] = AT_PHENT;
  auxv[auxc++] = aux->phent;
  auxv[auxc++] = AT_PHNUM;
  auxv[auxc++] = aux->phnum;
  auxv[auxc++] = AT_PAGESZ;
  auxv[auxc++] = ATTO_PAGE_SIZE;
  auxv[auxc++] = AT_BASE;
  auxv[auxc++] = aux->base;
  auxv[auxc++] = AT_FLAGS;
  auxv[auxc++] = 0;
  auxv[auxc++] = AT_ENTRY;
  auxv[auxc++] = aux->entry;
  auxv[auxc++] = AT_UID;
  auxv[auxc++] = aux->uid;
  auxv[auxc++] = AT_EUID;
  auxv[auxc++] = aux->uid;
  auxv[auxc++] = AT_GID;
  auxv[auxc++] = aux->gid;
  auxv[auxc++] = AT_EGID;
  auxv[auxc++] = aux->gid;
  auxv[auxc++] = AT_HWCAP;
  auxv[auxc++] = 0;
  auxv[auxc++] = AT_CLKTCK;
  auxv[auxc++] = 100;
  auxv[auxc++] = AT_SECURE;
  auxv[auxc++] = 0;
  auxv[auxc++] = AT_RANDOM;
  auxv[auxc++] = stack_base + random_offset;
  auxv[auxc++] = AT_EXECFN;
  auxv[auxc++] = stack_base + execfn_offset;
  auxv[auxc++] = AT_NULL;
  auxv[auxc++] = 0;

  words = 1 + (uint64_t)args->argc + 1 + (uint64_t)args->envc + 1 + auxc;
  if (stack_pointer < words * sizeof(uint64_t))
    return false;
  stack_pointer -= words * sizeof(uint64_t);
  stack_pointer &= ~(size_t)0xf;

  table = (uint64_t *)(stack_memory + stack_pointer);
  table[0] = (uint64_t)args->argc;
  for (index = 0; index < args->argc; index++)
    table[1 + index] = stack_base + argument_offsets[index];
  table[1 + args->argc] = 0;
  for (index = 0; index < args->envc; index++)
    table[2 + args->argc + index] = stack_base + environment_offsets[index];
  table[2 + args->argc + args->envc] = 0;
  for (index = 0; index < (int)auxc; index++)
    table[3 + args->argc + args->envc + index] = auxv[index];

  *stack = stack_base + stack_pointer;
  return true;
}

static bool elf_validate(const struct elf64_ehdr *header, size_t image_size) {
  if (image_size < sizeof(struct elf64_ehdr))
    return false;
  if (memcmp(header->e_ident,
             "\x7f"
             "ELF",
             4) != 0)
    return false;
  if (header->e_ident[4] != 2 || header->e_ident[5] != 1)
    return false;
  if ((header->e_type != ELF_ET_EXEC && header->e_type != ELF_ET_DYN) ||
      header->e_machine != ELF_EM_X86_64)
    return false;
  if (header->e_phentsize < sizeof(struct elf64_phdr) || header->e_phnum == 0)
    return false;
  if (header->e_phoff > image_size ||
      header->e_phnum > (image_size - header->e_phoff) / header->e_phentsize)
    return false;
  return true;
}

static bool elf_find_min_vaddr(const uint8_t *image, size_t image_size,
                               uint64_t *min_vaddr_out) {
  const struct elf64_ehdr *header = (const struct elf64_ehdr *)image;
  uint16_t index;
  uint64_t min_vaddr = (uint64_t)-1;
  bool found_load = false;

  if (!elf_validate(header, image_size))
    return false;

  for (index = 0; index < header->e_phnum; index++) {
    const struct elf64_phdr *phdr =
        (const struct elf64_phdr *)(image + header->e_phoff +
                                    (uint64_t)index * header->e_phentsize);

    if (phdr->p_type != ELF_PT_LOAD)
      continue;
    if (!found_load || phdr->p_vaddr < min_vaddr)
      min_vaddr = phdr->p_vaddr;
    found_load = true;
  }

  if (!found_load)
    return false;

  *min_vaddr_out = min_vaddr;
  return true;
}

static bool elf_load_bias(const struct elf64_ehdr *header, uint64_t min_vaddr,
                          uint64_t desired_base, uint64_t *bias_out) {
  if (header->e_type != ELF_ET_DYN) {
    *bias_out = 0;
    return true;
  }
  if (min_vaddr > desired_base)
    return false;
  *bias_out = desired_base - min_vaddr;
  return true;
}

static bool phdr_runtime_addr(const uint8_t *image, size_t image_size,
                              uint64_t bias, uint64_t *phdr_addr) {
  const struct elf64_ehdr *header = (const struct elf64_ehdr *)image;
  uint16_t index;
  uint64_t phoff = header->e_phoff;
  uint64_t phsize = (uint64_t)header->e_phentsize * (uint64_t)header->e_phnum;

  (void)image_size;
  for (index = 0; index < header->e_phnum; index++) {
    const struct elf64_phdr *phdr =
        (const struct elf64_phdr *)(image + header->e_phoff +
                                    (uint64_t)index * header->e_phentsize);
    uint64_t offset;

    if (phdr->p_type != ELF_PT_LOAD)
      continue;
    if (phoff < phdr->p_offset)
      continue;
    offset = phoff - phdr->p_offset;
    if (offset > phdr->p_filesz || phsize > phdr->p_filesz - offset)
      continue;
    *phdr_addr = bias + phdr->p_vaddr + offset;
    return true;
  }

  return false;
}

static bool load_elf_image(uint64_t cr3, const uint8_t *image,
                           size_t image_size, uint64_t bias,
                           uint64_t *entry_out, uint64_t *min_vaddr_out,
                           bool *found_load_out) {
  const struct elf64_ehdr *header = (const struct elf64_ehdr *)image;
  uint16_t index;
  uint64_t min_vaddr = (uint64_t)-1;
  bool found_load = false;

  if (!elf_validate(header, image_size))
    return false;

  for (index = 0; index < header->e_phnum; index++) {
    const struct elf64_phdr *phdr =
        (const struct elf64_phdr *)(image + header->e_phoff +
                                    (uint64_t)index * header->e_phentsize);

    if (phdr->p_type != ELF_PT_LOAD)
      continue;
    if (!found_load || phdr->p_vaddr < min_vaddr)
      min_vaddr = phdr->p_vaddr;
    found_load = true;
    if (!load_segment(cr3, image, image_size, phdr, bias))
      return false;
  }

  if (!found_load)
    return false;
  if (bias + header->e_entry < bias || bias + header->e_entry >= USER_LIMIT)
    return false;

  *entry_out = bias + header->e_entry;
  *min_vaddr_out = min_vaddr;
  *found_load_out = true;
  return true;
}

static bool read_interp_path(const uint8_t *image, size_t image_size,
                             const struct elf64_phdr *phdr, char *path,
                             size_t path_size) {
  size_t length;

  if (phdr->p_filesz == 0 || phdr->p_filesz > path_size)
    return false;
  if (phdr->p_offset > image_size ||
      phdr->p_filesz > image_size - phdr->p_offset)
    return false;

  length = (size_t)phdr->p_filesz;
  memcpy(path, image + phdr->p_offset, length);
  if (path[length - 1] == '\0')
    return true;
  if (length >= path_size)
    return false;
  path[length] = '\0';
  return true;
}

static bool map_sigreturn_trampoline(uint64_t cr3) {
  static const uint8_t code[] = {
      0xb8, 0x0f, 0x00, 0x00, 0x00, /* mov $15, %eax (SYS_rt_sigreturn) */
      0x0f, 0x05,                   /* syscall */
      0xcc                          /* int3 guard */
  };
  uint64_t phys = phys_alloc_page();
  uint8_t *page;

  if (phys == 0)
    return false;

  page_ref_set(phys, 1);
  page = phys_to_virt(phys);
  memset(page, 0, ATTO_PAGE_SIZE);
  memcpy(page, code, sizeof(code));

  if (!paging_map_page_in(cr3, USER_SIGRETURN_TRAMPOLINE, phys, PAGING_USER)) {
    phys_free_page(phys);
    return false;
  }

  return true;
}

#ifndef ATTO_ASLR_DISABLED
static uint64_t g_aslr_seed;

static uint64_t aslr_next_seed(void) {
  uint32_t lo;
  uint32_t hi;
  uint64_t v;

  __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
  v = ((uint64_t)hi << 32) | lo;
  v ^= (uint64_t)(uintptr_t)&v * 0x9e3779b97f4a7c15ULL;
  v ^= g_aslr_seed * 0xbf58476d1ce4e5b9ULL;
  if (v == 0)
    v = 1;
  g_aslr_seed = v;
  return v;
}
#endif

static struct aslr_layout aslr_choose_layout(uint64_t mmap_base_default,
                                             uint64_t *out_seed) {
  struct aslr_layout layout;
  uint64_t seed = 0;

#ifndef ATTO_ASLR_DISABLED
  seed = aslr_next_seed();
  layout = aslr_pick_layout(&seed, USER_PIE_BASE, USER_STACK_TOP,
                            mmap_base_default, ATTO_PAGE_SIZE);
  if (layout.exe_base >= USER_LIMIT || layout.stack_top >= USER_LIMIT ||
      layout.mmap_base >= USER_LIMIT) {
    printk("aslr: fallback to fixed layout\n");
    layout.exe_base = USER_PIE_BASE;
    layout.stack_top = USER_STACK_TOP;
    layout.mmap_base = mmap_base_default;
  }
#else
  layout.exe_base = USER_PIE_BASE;
  layout.stack_top = USER_STACK_TOP;
  layout.mmap_base = mmap_base_default;
#endif
  if (out_seed != NULL)
    *out_seed = seed;
  return layout;
}

bool user_load_program(const char *path, const struct user_args *args,
                       uint64_t *cr3, uint64_t *entry, uint64_t *stack) {
  struct vfs_node *node = vfs_lookup(path);
  const uint8_t *image;
  size_t image_size;
  const struct elf64_ehdr *header;
  struct user_args default_args;
  struct user_auxv_info aux;
  uint64_t address_space;
  uint16_t index;
  uint64_t stack_phys;
  uint64_t min_vaddr = 0;
  uint64_t main_bias = 0;
  uint64_t interp_bias = 0;
  uint64_t main_entry = 0;
  uint64_t interp_entry = 0;
  uint64_t phdr_addr = 0;
  bool found_load = false;
  bool has_interp = false;
  char interp_path[128];
  struct aslr_layout layout;
  uint64_t aslr_seed = 0;

  if (node == NULL)
    return false;

  if (args == NULL) {
    memset(&default_args, 0, sizeof(default_args));
    default_args.argc = 1;
    default_args.argv[0] = path;
    args = &default_args;
  }

  image = vfs_data(node);
  image_size = vfs_size(node);
  if (image == NULL ||
      !elf_validate((const struct elf64_ehdr *)image, image_size))
    return false;

  header = (const struct elf64_ehdr *)image;
  layout = aslr_choose_layout(task_current_mmap_next(), &aslr_seed);
#ifndef ATTO_ASLR_DISABLED
  task_set_current_mmap_next(layout.mmap_base);
#else
  (void)aslr_seed;
#endif

  if (!elf_find_min_vaddr(image, image_size, &min_vaddr))
    return false;
  if (!elf_load_bias(header, min_vaddr, layout.exe_base, &main_bias)) {
    printk("aslr: fallback fixed exe base\n");
    layout.exe_base = USER_PIE_BASE;
    if (!elf_load_bias(header, min_vaddr, layout.exe_base, &main_bias))
      return false;
  }

  address_space = paging_create_address_space();
  if (address_space == 0)
    return false;

  if (!map_sigreturn_trampoline(address_space))
    goto fail;

  if (!load_elf_image(address_space, image, image_size, main_bias, &main_entry,
                      &min_vaddr, &found_load))
    goto fail;

  if (!phdr_runtime_addr(image, image_size, main_bias, &phdr_addr))
    phdr_addr = main_bias + min_vaddr + header->e_phoff;

  for (index = 0; index < header->e_phnum; index++) {
    const struct elf64_phdr *phdr =
        (const struct elf64_phdr *)(image + header->e_phoff +
                                    (uint64_t)index * header->e_phentsize);

    if (phdr->p_type != ELF_PT_INTERP)
      continue;
    if (has_interp)
      goto fail;
    if (!read_interp_path(image, image_size, phdr, interp_path,
                          sizeof(interp_path)))
      goto fail;
    has_interp = true;
  }

  memset(&aux, 0, sizeof(aux));
  aux.phdr = phdr_addr;
  aux.phent = (uint64_t)sizeof(struct elf64_phdr);
  aux.phnum = header->e_phnum;
  aux.entry = main_entry;
  aux.base = 0;
  aux.uid = 0;
  aux.gid = 0;

  if (has_interp) {
    struct vfs_node *interp_node = vfs_lookup(interp_path);
    const uint8_t *interp_image;
    size_t interp_size;
    const struct elf64_ehdr *interp_header;
    uint64_t interp_min = 0;
    bool interp_loaded = false;

    if (interp_node == NULL) {
      printk("atto: missing PT_INTERP %s for %s\n", interp_path, path);
      goto fail;
    }

    interp_image = vfs_data(interp_node);
    interp_size = vfs_size(interp_node);
    if (interp_image == NULL ||
        !elf_validate((const struct elf64_ehdr *)interp_image, interp_size))
      goto fail;

    interp_header = (const struct elf64_ehdr *)interp_image;
    if (!elf_find_min_vaddr(interp_image, interp_size, &interp_min)) {
      printk("atto: invalid PT_INTERP %s for %s\n", interp_path, path);
      goto fail;
    }
    if (!elf_load_bias(interp_header, interp_min, USER_INTERP_BASE,
                       &interp_bias)) {
      printk("atto: PT_INTERP %s has unsupported layout for %s\n", interp_path,
             path);
      goto fail;
    }
    if (!load_elf_image(address_space, interp_image, interp_size, interp_bias,
                        &interp_entry, &interp_min, &interp_loaded)) {
      printk("atto: failed to load PT_INTERP %s for %s\n", interp_path, path);
      goto fail;
    }

    aux.base = interp_bias;
  }

  stack_phys = phys_alloc_pages(USER_STACK_PAGES);
  if (stack_phys == 0)
    goto fail;

  memset(phys_to_virt(stack_phys), 0, USER_STACK_PAGES * ATTO_PAGE_SIZE);
  if (!build_stack(address_space, stack_phys, layout.stack_top, args, &aux,
                   stack)) {
    if (layout.stack_top != USER_STACK_TOP) {
      printk("aslr: fallback fixed stack\n");
      layout.stack_top = USER_STACK_TOP;
      if (!build_stack(address_space, stack_phys, layout.stack_top, args, &aux,
                       stack))
        goto fail;
    } else {
      goto fail;
    }
  }

#ifndef ATTO_ASLR_DISABLED
  printk("aslr: exe=0x%lx lib=0x%lx stack=0x%lx\n",
         (unsigned long)layout.exe_base, (unsigned long)layout.mmap_base,
         (unsigned long)layout.stack_top);
#else
  printk("aslr: disabled\n");
#endif

  *cr3 = address_space;
  *entry = has_interp ? interp_entry : main_entry;
  return true;

fail:
  paging_destroy_address_space(address_space);
  return false;
}

bool user_load_init(uint64_t *cr3, uint64_t *entry, uint64_t *stack) {
  return user_load_program("/init", NULL, cr3, entry, stack);
}

bool user_init_exited(void) {
  return init_exited;
}

void user_note_init_exit(void) {
  init_exited = true;
}
