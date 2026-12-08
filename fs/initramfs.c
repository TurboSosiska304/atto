/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/boot.h>
#include <atto/initramfs.h>
#include <atto/phys.h>
#include <atto/string.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CPIO_HEADER_SIZE 110
#define CPIO_PATH_SIZE 128
/*
 * Larger initramfs payloads (for example the ~2.5 MiB Intel 8265 firmware)
 * must fit. The file is copied into one contiguous allocation; the buddy
 * allocator supports at most order ATTO_MAX_ORDER-1 (4 MiB for 4 KiB pages).
 */
#define INITRAMFS_MAX_FILE_SIZE (4ULL << 20)

struct cpio_header {
  char magic[6];
  char ino[8];
  char mode[8];
  char uid[8];
  char gid[8];
  char nlink[8];
  char mtime[8];
  char filesize[8];
  char devmajor[8];
  char devminor[8];
  char rdevmajor[8];
  char rdevminor[8];
  char namesize[8];
  char check[8];
} __attribute__((packed));

static int hex_value(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

static uint64_t parse_hex(const char *text) {
  uint64_t value = 0;
  size_t index;

  for (index = 0; index < 8; index++) {
    int digit = hex_value(text[index]);

    if (digit < 0)
      return UINT64_MAX;

    value = (value << 4) | (uint64_t)digit;
  }

  return value;
}

static uintptr_t align_up4(uintptr_t value) {
  return (value + 3) & ~(uintptr_t)3;
}

static bool make_path(const char *name, uint64_t namesize, char *path,
                      size_t path_size) {
  size_t start = 0;
  size_t end;

  if (namesize == 0)
    return false;

  end = (size_t)namesize;
  if (end > 0 && name[end - 1] == '\0')
    end--;

  while (start + 1 < end && name[start] == '.' && name[start + 1] == '/')
    start += 2;

  while (start < end && name[start] == '/')
    start++;

  while (end > start && name[end - 1] == '/')
    end--;

  if (end == start)
    return false;
  if (end - start == 1 && name[start] == '.')
    return false;
  if (end - start == 2 && name[start] == '.' && name[start + 1] == '.')
    return false;
  if (end - start + 2 > path_size)
    return false;

  path[0] = '/';
  memcpy(path + 1, name + start, end - start);
  path[1 + (end - start)] = '\0';
  return true;
}

static bool unpack_module(const struct boot_module *module, bool *found) {
  const uint8_t *cursor = module->address;
  const uint8_t *end = cursor + module->size;

  while ((uintptr_t)cursor + CPIO_HEADER_SIZE <= (uintptr_t)end) {
    const struct cpio_header *header = (const struct cpio_header *)cursor;
    const char *name = (const char *)(cursor + CPIO_HEADER_SIZE);
    const uint8_t *data;
    uint64_t mode;
    uint64_t filesize;
    uint64_t namesize;
    uint64_t uid;
    uint64_t gid;
    uintptr_t next;
    char path[CPIO_PATH_SIZE];

    if (memcmp(header->magic, "070701", 6) != 0 &&
        memcmp(header->magic, "070702", 6) != 0)
      return false;

    mode = parse_hex(header->mode);
    filesize = parse_hex(header->filesize);
    namesize = parse_hex(header->namesize);
    uid = parse_hex(header->uid);
    gid = parse_hex(header->gid);

    if (mode == UINT64_MAX || filesize == UINT64_MAX ||
        namesize == UINT64_MAX || namesize == 0 || uid > UINT32_MAX ||
        gid > UINT32_MAX)
      return false;

    if ((uintptr_t)name + namesize > (uintptr_t)end)
      return false;

    data = (const uint8_t *)align_up4((uintptr_t)(name + namesize));
    if ((uintptr_t)data + filesize > (uintptr_t)end)
      return false;

    next = align_up4((uintptr_t)(data + filesize));
    if (next > (uintptr_t)end)
      return false;

    if (namesize == 11 && memcmp(name, "TRAILER!!!", 10) == 0)
      break;

    if (make_path(name, namesize, path, sizeof(path))) {
      if ((mode & 0170000) == 0040000) {
        struct vfs_node *node = vfs_lookup(path);

        if (node == NULL)
          node = vfs_create(path, VFS_DIR);
        if (node == NULL)
          return false;

        vfs_set_metadata(node, (uint32_t)(mode & 07777), (uint32_t)uid,
                         (uint32_t)gid);
      } else if ((mode & 0170000) == 0100000) {
        struct vfs_node *node = vfs_create(path, VFS_FILE);

        if (node == NULL)
          node = vfs_lookup(path);
        if (node == NULL || filesize > INITRAMFS_MAX_FILE_SIZE)
          return false;

        if (filesize != 0) {
          uint64_t pages =
              (filesize + ATTO_PAGE_SIZE - 1) / ATTO_PAGE_SIZE;
          uint64_t phys = phys_alloc_pages(pages);
          uint8_t *destination;

          if (phys == 0)
            return false;

          destination = phys_to_virt(phys);
          memset(destination, 0, pages * ATTO_PAGE_SIZE);
          memcpy(destination, data, (size_t)filesize);

          if (!vfs_set_readonly_data(node, destination, (size_t)filesize))
            return false;
        } else if (!vfs_set_readonly_data(node, NULL, 0)) {
          return false;
        }

        vfs_set_metadata(node, (uint32_t)(mode & 07777), (uint32_t)uid,
                         (uint32_t)gid);
      }
    }

    *found = true;
    cursor = (const uint8_t *)next;
  }

  return true;
}

bool initramfs_unpack(const struct boot_info *info) {
  uint64_t index;
  bool found = false;

  if (info->modules == NULL)
    return false;

  for (index = 0; index < info->module_count; index++) {
    if (!unpack_module(&info->modules[index], &found))
      return false;
  }

  return found;
}
