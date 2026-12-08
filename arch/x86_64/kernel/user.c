/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/page_ref.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/string.h>
#include <atto/user.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USER_STACK_TOP 0x0000000000800000ULL
#define USER_STACK_PAGES 4
#define USER_STACK_BASE (USER_STACK_TOP - USER_STACK_PAGES * ATTO_PAGE_SIZE)
#define USER_LIMIT 0x0000800000000000ULL

#define ELF_ET_EXEC 2
#define ELF_EM_X86_64 62
#define ELF_PT_LOAD 1
#define ELF_PF_X 1
#define ELF_PF_W 2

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
                         const struct elf64_phdr *phdr) {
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

  segment_end = phdr->p_vaddr + phdr->p_memsz;
  if (segment_end >= USER_LIMIT || segment_end > USER_STACK_BASE)
    return false;

  page_start = align_down_page(phdr->p_vaddr);
  page_end = align_up_page(segment_end);

  for (page = page_start; page < page_end; page += ATTO_PAGE_SIZE) {
    uint64_t file_start = phdr->p_vaddr;
    uint64_t file_end = phdr->p_vaddr + phdr->p_filesz;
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
             image + phdr->p_offset + (copy_start - phdr->p_vaddr),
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
  uint64_t uid;
  uint64_t gid;
};

static bool build_stack(uint64_t cr3, uint64_t stack_phys,
                        const struct user_args *args,
                        const struct user_auxv_info *aux, uint64_t *stack) {
  uint8_t *stack_memory = phys_to_virt(stack_phys);
  size_t stack_size = USER_STACK_PAGES * ATTO_PAGE_SIZE;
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
    if (!paging_map_page_in(cr3, USER_STACK_BASE + index * ATTO_PAGE_SIZE,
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
  auxv[auxc++] = 0;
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
  auxv[auxc++] = USER_STACK_BASE + random_offset;
  auxv[auxc++] = AT_EXECFN;
  auxv[auxc++] = USER_STACK_BASE + execfn_offset;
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
    table[1 + index] = USER_STACK_BASE + argument_offsets[index];
  table[1 + args->argc] = 0;
  for (index = 0; index < args->envc; index++)
    table[2 + args->argc + index] =
        USER_STACK_BASE + environment_offsets[index];
  table[2 + args->argc + args->envc] = 0;
  for (index = 0; index < (int)auxc; index++)
    table[3 + args->argc + args->envc + index] = auxv[index];

  *stack = USER_STACK_BASE + stack_pointer;
  return true;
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
  uint64_t min_vaddr = (uint64_t)-1;
  bool found_load = false;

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
  if (image == NULL || image_size < sizeof(struct elf64_ehdr))
    return false;

  header = (const struct elf64_ehdr *)image;
  if (memcmp(header->e_ident,
             "\x7f"
             "ELF",
             4) != 0)
    return false;
  if (header->e_ident[4] != 2 || header->e_ident[5] != 1)
    return false;
  if ((header->e_type != ELF_ET_EXEC && header->e_type != 3) ||
      header->e_machine != ELF_EM_X86_64)
    return false;
  if (header->e_phentsize < sizeof(struct elf64_phdr) || header->e_phnum == 0)
    return false;
  if (header->e_phoff > image_size ||
      header->e_phnum > (image_size - header->e_phoff) / header->e_phentsize)
    return false;
  if (header->e_entry >= USER_LIMIT)
    return false;

  address_space = paging_create_address_space();
  if (address_space == 0)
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
    if (!load_segment(address_space, image, image_size, phdr))
      goto fail;
  }

  if (!found_load)
    goto fail;

  stack_phys = phys_alloc_pages(USER_STACK_PAGES);
  if (stack_phys == 0)
    goto fail;

  memset(phys_to_virt(stack_phys), 0, USER_STACK_PAGES * ATTO_PAGE_SIZE);
  memset(&aux, 0, sizeof(aux));
  aux.phdr = min_vaddr + header->e_phoff;
  aux.phent = header->e_phentsize;
  aux.phnum = header->e_phnum;
  aux.entry = header->e_entry;
  aux.uid = 0;
  aux.gid = 0;
  if (!build_stack(address_space, stack_phys, args, &aux, stack))
    goto fail;

  *cr3 = address_space;
  *entry = header->e_entry;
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
