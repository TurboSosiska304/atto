/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/string.h>
#include <atto/user.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USER_STACK_TOP 0x0000000000800000ULL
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
  if (segment_end >= USER_LIMIT ||
      segment_end > USER_STACK_TOP - ATTO_PAGE_SIZE)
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

bool user_load_program(const char *path, uint64_t *cr3, uint64_t *entry,
                       uint64_t *stack) {
  struct vfs_node *node = vfs_lookup(path);
  const uint8_t *image;
  size_t image_size;
  const struct elf64_ehdr *header;
  uint64_t address_space;
  uint16_t index;
  uint64_t stack_phys;

  if (node == NULL)
    return false;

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
  if (header->e_type != ELF_ET_EXEC || header->e_machine != ELF_EM_X86_64)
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
    if (!load_segment(address_space, image, image_size, phdr))
      return false;
  }

  stack_phys = phys_alloc_page();
  if (stack_phys == 0)
    return false;

  memset(phys_to_virt(stack_phys), 0, ATTO_PAGE_SIZE);
  if (!paging_map_page_in(address_space, USER_STACK_TOP - ATTO_PAGE_SIZE,
                          stack_phys,
                          PAGING_USER | PAGING_WRITABLE | PAGING_NO_EXECUTE))
    return false;

  *cr3 = address_space;
  *entry = header->e_entry;
  *stack = USER_STACK_TOP;
  return true;
}

bool user_load_init(uint64_t *cr3, uint64_t *entry, uint64_t *stack) {
  return user_load_program("/init", cr3, entry, stack);
}

bool user_init_exited(void) {
  return init_exited;
}

void user_note_init_exit(void) {
  init_exited = true;
}
