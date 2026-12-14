/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/spinlock.h>

#include <stdbool.h>
#include <stdint.h>

struct file;
struct page_cache;

#define VMA_PROT_READ 0x1u
#define VMA_PROT_WRITE 0x2u
#define VMA_PROT_EXEC 0x4u

#define VMA_FLAG_PRIVATE 0x01u
#define VMA_FLAG_SHARED 0x02u
#define VMA_FLAG_ANONYMOUS 0x04u
#define VMA_FLAG_FILE 0x08u

/*
 * A virtual memory area.
 *
 * VMAs describe user mappings in an address space. The list is owned by
 * struct task_mm and protected by task_mm::lock. File-backed VMAs hold a
 * file reference; anonymous VMAs have file == NULL.
 *
 * start/end are page-aligned byte addresses, end is exclusive. file_offset is
 * the file offset corresponding to start.
 */
struct vm_area {
  uint64_t start;
  uint64_t end;
  uint32_t prot;
  uint32_t flags;
  struct file *file;
  uint64_t file_offset;
  struct vm_area *next;
};

struct task_mm {
  uint64_t cr3;
  uint32_t refs;
  struct spinlock lock;
  struct vm_area *vmas;
};

void vma_mm_init(struct task_mm *mm);
void vma_mm_destroy(struct task_mm *mm);
void vma_mm_clear(struct task_mm *mm);
int vma_clone_mm(struct task_mm *dst, struct task_mm *src);
int vma_add(struct task_mm *mm, uint64_t start, uint64_t end, uint32_t prot,
            uint32_t flags, struct file *file, uint64_t file_offset);
int vma_remove(struct task_mm *mm, uint64_t start, uint64_t end, uint64_t cr3);
int vma_protect(struct task_mm *mm, uint64_t start, uint64_t end, uint32_t prot,
                uint64_t cr3);
bool vma_lookup(struct task_mm *mm, uint64_t addr, struct vm_area *out);

/*
 * Resolve a user page fault against the VMA list.
 *
 * \returns 0 when the fault was resolved, or a negative errno when the access
 * is invalid or memory could not be allocated/mapped.
 */
int vma_handle_fault(struct task_mm *mm, uint64_t fault_addr, uint64_t error);
