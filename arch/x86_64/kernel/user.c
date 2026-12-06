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

#define USER_BASE 0x0000004000000000ULL
#define USER_STACK_TOP 0x0000004000200000ULL
#define USER_MAX_IMAGE 2048

static volatile bool init_exited;

bool user_load_init(uint64_t *cr3, uint64_t *entry, uint64_t *stack) {
  struct vfs_node *node = vfs_lookup("/init");
  uint8_t image[USER_MAX_IMAGE];
  uint64_t address_space;
  int size;
  size_t pages;
  size_t copied = 0;
  size_t index;

  if (node == NULL)
    return false;

  size = vfs_read(node, image, sizeof(image), 0);
  if (size <= 0)
    return false;

  address_space = paging_create_address_space();
  if (address_space == 0)
    return false;

  pages = ((size_t)size + ATTO_PAGE_SIZE - 1) / ATTO_PAGE_SIZE;

  for (index = 0; index < pages; index++) {
    uint64_t phys = phys_alloc_page();
    uint8_t *page;
    size_t chunk;

    if (phys == 0)
      return false;

    page = phys_to_virt(phys);
    memset(page, 0, ATTO_PAGE_SIZE);

    chunk = (size_t)size - copied;
    if (chunk > ATTO_PAGE_SIZE)
      chunk = ATTO_PAGE_SIZE;

    memcpy(page, image + copied, chunk);
    copied += chunk;

    if (!paging_map_page_in(address_space, USER_BASE + index * ATTO_PAGE_SIZE,
                            phys, PAGING_USER))
      return false;
  }

  {
    uint64_t stack_phys = phys_alloc_page();

    if (stack_phys == 0)
      return false;

    memset(phys_to_virt(stack_phys), 0, ATTO_PAGE_SIZE);
    if (!paging_map_page_in(address_space, USER_STACK_TOP - ATTO_PAGE_SIZE,
                            stack_phys,
                            PAGING_USER | PAGING_WRITABLE | PAGING_NO_EXECUTE))
      return false;
  }

  *cr3 = address_space;
  *entry = USER_BASE;
  *stack = USER_STACK_TOP;
  return true;
}

bool user_init_exited(void) {
  return init_exited;
}

void user_note_init_exit(void) {
  init_exited = true;
}
