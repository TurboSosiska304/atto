/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/errno.h>
#include <atto/file.h>
#include <atto/page_cache.h>
#include <atto/page_ref.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/vfs.h>
#include <atto/vma.h>

#include <stddef.h>
#include <stdint.h>

static void vma_unmap_page(uint64_t cr3, uint64_t va,
                           struct vm_area *vma __attribute__((unused))) {
  uint64_t phys = 0;

  if (!paging_unmap_page_in(cr3, va, &phys) || phys == 0)
    return;

  if (page_ref_dec(phys))
    phys_free_page(phys);
}

void vma_mm_init(struct task_mm *mm) {
  if (mm == NULL)
    return;
  mm->vmas = NULL;
}

static void vma_free(struct vm_area *vma) {
  if (vma == NULL)
    return;
  if (vma->file != NULL)
    file_unref(vma->file);
  kfree(vma);
}

void vma_mm_destroy(struct task_mm *mm) {
  struct vm_area *vma;

  if (mm == NULL)
    return;

  vma = mm->vmas;
  mm->vmas = NULL;
  while (vma != NULL) {
    struct vm_area *next = vma->next;
    vma_free(vma);
    vma = next;
  }
}

void vma_mm_clear(struct task_mm *mm) {
  struct vm_area *vma;

  if (mm == NULL)
    return;

  spin_lock(&mm->lock);
  vma = mm->vmas;
  mm->vmas = NULL;
  spin_unlock(&mm->lock);
  while (vma != NULL) {
    struct vm_area *next = vma->next;
    vma_free(vma);
    vma = next;
  }
}

static struct vm_area *vma_alloc(uint64_t start, uint64_t end, uint32_t prot,
                                 uint32_t flags, struct file *file,
                                 uint64_t file_offset) {
  struct vm_area *vma = kmalloc(sizeof(struct vm_area));

  if (vma == NULL)
    return NULL;
  vma->start = start;
  vma->end = end;
  vma->prot = prot;
  vma->flags = flags;
  vma->file = file;
  vma->file_offset = file_offset;
  vma->next = NULL;
  if (file != NULL)
    file_ref(file);
  return vma;
}

int vma_clone_mm(struct task_mm *dst, struct task_mm *src) {
  struct vm_area *src_vma;
  struct vm_area **tail;

  if (dst == NULL || src == NULL)
    return -EINVAL;

  spin_lock(&src->lock);
  tail = &dst->vmas;
  for (src_vma = src->vmas; src_vma != NULL; src_vma = src_vma->next) {
    struct vm_area *copy =
        vma_alloc(src_vma->start, src_vma->end, src_vma->prot, src_vma->flags,
                  src_vma->file, src_vma->file_offset);
    if (copy == NULL) {
      spin_unlock(&src->lock);
      vma_mm_destroy(dst);
      return -ENOMEM;
    }
    *tail = copy;
    tail = &copy->next;
  }
  spin_unlock(&src->lock);
  return 0;
}
static bool vma_overlaps(const struct vm_area *vma, uint64_t start,
                         uint64_t end) {
  return start < vma->end && end > vma->start;
}

int vma_add(struct task_mm *mm, uint64_t start, uint64_t end, uint32_t prot,
            uint32_t flags, struct file *file, uint64_t file_offset) {
  struct vm_area *vma;
  struct vm_area *cur;
  struct vm_area *prev;

  if (mm == NULL || end <= start || (start & (ATTO_PAGE_SIZE - 1)) != 0 ||
      (end & (ATTO_PAGE_SIZE - 1)) != 0)
    return -EINVAL;

  vma = vma_alloc(start, end, prot, flags, file, file_offset);
  if (vma == NULL)
    return -ENOMEM;

  spin_lock(&mm->lock);
  /* Remove/trim overlapping VMAs (simple replacement for fixed/overlap cases).
   */
  prev = NULL;
  cur = mm->vmas;
  while (cur != NULL) {
    struct vm_area *next = cur->next;

    if (!vma_overlaps(cur, start, end)) {
      prev = cur;
      cur = next;
      continue;
    }

    if (cur->start >= start && cur->end <= end) {
      /* fully covered */
      if (prev != NULL)
        prev->next = next;
      else
        mm->vmas = next;
      vma_free(cur);
      cur = next;
      continue;
    }

    if (cur->start < start && cur->end > end) {
      /* split into left and right */
      struct vm_area *right =
          vma_alloc(end, cur->end, cur->prot, cur->flags, cur->file,
                    cur->file_offset + (end - cur->start));
      if (right == NULL) {
        spin_unlock(&mm->lock);
        vma_free(vma);
        return -ENOMEM;
      }
      cur->end = start;
      right->next = cur->next;
      cur->next = right;
      prev = right;
      cur = right->next;
      continue;
    }

    if (cur->start < start) {
      /* trim right side */
      cur->end = start;
      prev = cur;
      cur = next;
      continue;
    }

    /* trim left side */
    cur->file_offset += (end - cur->start);
    cur->start = end;
    prev = cur;
    cur = next;
  }

  /* insert sorted by start */
  prev = NULL;
  cur = mm->vmas;
  while (cur != NULL && cur->start < vma->start) {
    prev = cur;
    cur = cur->next;
  }
  vma->next = cur;
  if (prev != NULL)
    prev->next = vma;
  else
    mm->vmas = vma;
  spin_unlock(&mm->lock);
  return 0;
}
static int vma_remove_range_locked(struct task_mm *mm, uint64_t start,
                                   uint64_t end, uint64_t cr3) {
  struct vm_area *cur = mm->vmas;
  struct vm_area *prev = NULL;

  while (cur != NULL) {
    struct vm_area *next = cur->next;
    uint64_t ovl_start;
    uint64_t ovl_end;
    uint64_t va;

    if (!vma_overlaps(cur, start, end)) {
      prev = cur;
      cur = next;
      continue;
    }

    ovl_start = cur->start > start ? cur->start : start;
    ovl_end = cur->end < end ? cur->end : end;

    for (va = ovl_start; va < ovl_end; va += ATTO_PAGE_SIZE)
      vma_unmap_page(cr3, va, cur);

    if (cur->start >= start && cur->end <= end) {
      if (prev != NULL)
        prev->next = next;
      else
        mm->vmas = next;
      vma_free(cur);
      cur = next;
      continue;
    }

    if (cur->start < start && cur->end > end) {
      struct vm_area *right =
          vma_alloc(end, cur->end, cur->prot, cur->flags, cur->file,
                    cur->file_offset + (end - cur->start));
      if (right == NULL)
        return -ENOMEM;
      cur->end = start;
      right->next = next;
      cur->next = right;
      prev = right;
      cur = next;
      continue;
    }

    if (cur->start < start) {
      cur->end = start;
      prev = cur;
      cur = next;
      continue;
    }

    cur->file_offset += (end - cur->start);
    cur->start = end;
    prev = cur;
    cur = next;
  }

  return 0;
}

int vma_remove(struct task_mm *mm, uint64_t start, uint64_t end, uint64_t cr3) {
  int rc;

  if (mm == NULL || end <= start)
    return -EINVAL;

  spin_lock(&mm->lock);
  rc = vma_remove_range_locked(mm, start, end, cr3);
  spin_unlock(&mm->lock);
  return rc;
}

int vma_protect(struct task_mm *mm, uint64_t start, uint64_t end, uint32_t prot,
                uint64_t cr3) {
  struct vm_area *cur;
  uint64_t va;

  if (mm == NULL || end <= start)
    return -EINVAL;

  spin_lock(&mm->lock);
  for (cur = mm->vmas; cur != NULL; cur = cur->next) {
    uint64_t ovl_start;
    uint64_t ovl_end;

    if (!vma_overlaps(cur, start, end))
      continue;

    ovl_start = cur->start > start ? cur->start : start;
    ovl_end = cur->end < end ? cur->end : end;
    /* Update VMA prot for the whole covered VMA (simple). */
    cur->prot = prot;

    for (va = ovl_start; va < ovl_end; va += ATTO_PAGE_SIZE) {
      uint64_t set = PAGING_USER;
      uint64_t clear = 0;

      if ((prot & VMA_PROT_WRITE) != 0)
        set |= PAGING_WRITABLE;
      else
        clear |= PAGING_WRITABLE;
      if ((prot & VMA_PROT_EXEC) == 0)
        set |= PAGING_NO_EXECUTE;
      else
        clear |= PAGING_NO_EXECUTE;
      (void)paging_protect_page_in(cr3, va, set, clear);
    }
  }
  spin_unlock(&mm->lock);
  return 0;
}

bool vma_lookup(struct task_mm *mm, uint64_t addr, struct vm_area *out) {
  struct vm_area *cur;

  if (mm == NULL)
    return false;

  spin_lock(&mm->lock);
  for (cur = mm->vmas; cur != NULL; cur = cur->next) {
    if (addr >= cur->start && addr < cur->end) {
      if (out != NULL) {
        *out = *cur;
        out->file = NULL; /* borrowed; caller must not unref */
        out->next = NULL;
      }
      spin_unlock(&mm->lock);
      return true;
    }
  }
  spin_unlock(&mm->lock);
  return false;
}
static int vma_read_file_page(struct file *file, uint8_t *dst,
                              uint64_t offset) {
  uint64_t total = 0;

  memset(dst, 0, ATTO_PAGE_SIZE);
  while (total < ATTO_PAGE_SIZE) {
    size_t chunk = ATTO_PAGE_SIZE - (size_t)total;
    int64_t bytes;

    if (file->type == FILE_VFS) {
      bytes =
          vfs_read(file->node, dst + total, chunk, (size_t)(offset + total));
    } else if (file->type == FILE_BLOCK) {
      bytes = block_read_bytes(file->block, offset + total, dst + total, chunk);
    } else {
      return -EACCES;
    }
    if (bytes < 0)
      return (int)bytes;
    if (bytes == 0)
      break;
    total += (uint64_t)bytes;
    if ((uint64_t)bytes < chunk)
      break;
  }
  return 0;
}

struct vma_load_ctx {
  struct file *file;
};

static int vma_page_load(void *context, const void *owner, uint64_t index,
                         void *page) {
  struct vma_load_ctx *ctx = context;
  uint64_t offset = index * ATTO_PAGE_SIZE;
  (void)owner;

  return vma_read_file_page(ctx->file, (uint8_t *)page, offset);
}

static int vma_fault_file(struct task_mm *mm, const struct vm_area *vma,
                          uint64_t fault_addr, bool write) {
  uint64_t va = fault_addr & ~(uint64_t)(ATTO_PAGE_SIZE - 1);
  uint64_t page_index = (va - vma->start) / ATTO_PAGE_SIZE;
  uint64_t file_offset = vma->file_offset + page_index * ATTO_PAGE_SIZE;
  uint64_t phys;
  uint8_t *dst;
  uint64_t flags = PAGING_USER;
  struct page_cache *cache;
  int err = 0;

  if (vma->file == NULL)
    return -EFAULT;
  if (write && (vma->prot & VMA_PROT_WRITE) == 0)
    return -EACCES;
  if (write && (vma->flags & VMA_FLAG_SHARED) != 0)
    return -EACCES;

  phys = phys_alloc_page();
  if (phys == 0)
    return -ENOMEM;
  page_ref_set(phys, 1);
  dst = phys_to_virt(phys);
  memset(dst, 0, ATTO_PAGE_SIZE);

  /*
   * Obtain file data through the page cache. For VFS-backed files use
   * page_cache_get_page() (the spec path). The load callback reads through
   * the VFS; ext2 may populate the same cache key internally, in which case
   * our insert becomes a harmless duplicate and the existing page is used.
   */
  cache = page_cache_kernel();
  if (cache != NULL && vma->file->type == FILE_VFS && vma->file->node != NULL) {
    struct vma_load_ctx ctx = {.file = vma->file};
    struct page_cache_page *cache_page = page_cache_get_page(
        cache, vma->file->node, file_offset / ATTO_PAGE_SIZE, vma_page_load,
        &ctx, &err);
    if (cache_page == NULL) {
      page_ref_set(phys, 0);
      phys_free_page(phys);
      return err != 0 ? err : -EIO;
    }
    {
      const uint8_t *src = page_cache_map(cache, cache_page);
      if (src == NULL) {
        page_cache_put(cache, cache_page);
        page_ref_set(phys, 0);
        phys_free_page(phys);
        return -EIO;
      }
      memcpy(dst, src, ATTO_PAGE_SIZE);
    }
    page_cache_put(cache, cache_page);
  } else {
    err = vma_read_file_page(vma->file, dst, file_offset);
    if (err < 0) {
      page_ref_set(phys, 0);
      phys_free_page(phys);
      return err;
    }
  }

  if ((vma->prot & VMA_PROT_EXEC) == 0)
    flags |= PAGING_NO_EXECUTE;

  if ((vma->prot & VMA_PROT_WRITE) != 0 &&
      (vma->flags & VMA_FLAG_PRIVATE) != 0) {
    /*
     * MAP_PRIVATE: map read-only (COW) so the first write fault creates a
     * private writable copy and leaves the file/cache untouched.
     */
    flags |= PAGING_COW;
  } else if ((vma->prot & VMA_PROT_WRITE) != 0) {
    /* Shared writable mappings are rejected above. */
    flags |= PAGING_WRITABLE;
  }

  if (!paging_map_page_in(mm->cr3, va, phys, flags)) {
    page_ref_set(phys, 0);
    phys_free_page(phys);
    return -ENOMEM;
  }

  return 0;
}

static int vma_fault_anon(struct task_mm *mm, const struct vm_area *vma,
                          uint64_t fault_addr, bool write) {
  uint64_t va = fault_addr & ~(uint64_t)(ATTO_PAGE_SIZE - 1);
  uint64_t phys;
  uint64_t flags = PAGING_USER;

  if (write && (vma->prot & VMA_PROT_WRITE) == 0)
    return -EACCES;

  phys = phys_alloc_page();
  if (phys == 0)
    return -ENOMEM;
  page_ref_set(phys, 1);
  memset(phys_to_virt(phys), 0, ATTO_PAGE_SIZE);

  if ((vma->prot & VMA_PROT_WRITE) != 0)
    flags |= PAGING_WRITABLE;
  if ((vma->prot & VMA_PROT_EXEC) == 0)
    flags |= PAGING_NO_EXECUTE;

  if (!paging_map_page_in(mm->cr3, va, phys, flags)) {
    page_ref_set(phys, 0);
    phys_free_page(phys);
    return -ENOMEM;
  }
  return 0;
}

int vma_handle_fault(struct task_mm *mm, uint64_t fault_addr, uint64_t error) {
  struct vm_area vma;
  uint64_t va;
  bool write = (error & (1ULL << 1)) != 0;
  bool present = (error & (1ULL << 0)) != 0;
  int rc;

  if (mm == NULL)
    return -EFAULT;

  va = fault_addr & ~(uint64_t)(ATTO_PAGE_SIZE - 1);

  spin_lock(&mm->lock);
  {
    struct vm_area *cur;
    struct vm_area *found = NULL;

    for (cur = mm->vmas; cur != NULL; cur = cur->next) {
      if (va >= cur->start && va < cur->end) {
        found = cur;
        break;
      }
    }
    if (found == NULL) {
      spin_unlock(&mm->lock);
      return -EFAULT;
    }
    vma = *found;
    if (vma.file != NULL)
      file_ref(vma.file);
  }
  spin_unlock(&mm->lock);

  if (present) {
    /*
     * Present fault: protection violation. MAP_SHARED write is not supported.
     * Private file-backed COW is handled by paging_handle_cow() before this
     * function is called.
     */
    if (write && (vma.flags & VMA_FLAG_SHARED) != 0)
      rc = -EACCES;
    else if (write && (vma.prot & VMA_PROT_WRITE) == 0)
      rc = -EACCES;
    else
      rc = -EFAULT;
    goto out;
  }

  if (write && (vma.prot & VMA_PROT_WRITE) == 0) {
    rc = -EACCES;
    goto out;
  }
  if (write && (vma.flags & VMA_FLAG_SHARED) != 0) {
    rc = -EACCES;
    goto out;
  }

  if ((vma.flags & VMA_FLAG_FILE) != 0)
    rc = vma_fault_file(mm, &vma, fault_addr, write);
  else
    rc = vma_fault_anon(mm, &vma, fault_addr, write);

out:
  if (vma.file != NULL)
    file_unref(vma.file);
  return rc;
}
