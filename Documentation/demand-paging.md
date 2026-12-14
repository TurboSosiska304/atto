# Demand paging and file-backed mmap

This milestone adds a per-address-space VMA list and demand paging for
file-backed `MAP_PRIVATE` mappings.

## VMA model

`struct task_mm` owns a singly linked list of `struct vm_area` records:

- `start`/`end`: page-aligned user range, end exclusive.
- `prot`: `VMA_PROT_{READ,WRITE,EXEC}`.
- `flags`: `VMA_FLAG_{PRIVATE,SHARED,ANONYMOUS,FILE}`.
- `file`: referenced `struct file *` for file-backed mappings, or `NULL`.
- `file_offset`: file byte offset corresponding to `start`.

VMAs are protected by `task_mm::lock`. `vma_add`/`vma_remove`/`vma_protect`
update the list; `vma_remove` also unmaps present pages in the removed range.
`vma_clone_mm` copies the list and takes file references for fork.
`vma_mm_clear` drops the list without unmapping pages (used by exec before the
old address space is destroyed). `vma_mm_destroy` releases file references and
frees VMA records.

## mmap / munmap / mprotect / msync

- File-backed VFS/block `MAP_PRIVATE` `mmap` reserves the range and records a
  VMA. Pages are not populated eagerly; the first access faults them in.
- Anonymous mappings remain eagerly populated (bounded change).
- GPU mappings remain eagerly populated.
- `munmap` removes VMAs, unmaps pages, and drops file references.
- `mprotect` updates VMA protection and updates present PTEs.
- `msync` validates that the range starts in a known VMA and returns success.
  Private file-backed mappings are copied on fault so writes do not dirty the
  page cache; shared file-backed writes are not supported, so there are no
  dirty mmap cache pages to flush yet.

## Page fault handling

The x86_64 page fault handler first tries `paging_handle_cow()` (existing fork
COW). If that does not resolve the fault, it asks `vma_handle_fault()`.

For a not-present fault inside a file-backed VMA:

1. locate the VMA and compute the file page index;
2. obtain the file page through `page_cache_get_page()` (VFS path) and copy it
   into a newly allocated anonymous physical page;
3. map the anonymous page read-only. For a writable `MAP_PRIVATE` mapping the
   PTE is marked COW so the first write takes a private writable copy via the
   normal COW path.

For a not-present fault inside an anonymous VMA the kernel maps a zero-filled
writable page.

A fault outside every VMA is treated as a real bug: the kernel prints the
fault and panics for kernel faults or delivers SIGSEGV for user faults. A fault
inside a VMA that cannot be resolved (permission error, OOM, I/O error, or a
shared write) fails cleanly with SIGSEGV for the user fault.

## COW and shared writes

`MAP_PRIVATE` file mappings do not mutate the backing file or cache page.
Writes fault, copy, and leave the file unchanged.

`MAP_SHARED` file-backed mmap remains unsupported (`-ENOSYS` on mmap). A write
fault to a shared mapping returns a permission error to the fault path so the
cache is not corrupted until writeback exists.

## Locking

The VMA list is protected by `task_mm::lock`. The fault handler copies the
matching VMA metadata under the lock, releases it, performs I/O/page-cache
work, then maps the page. The page cache uses its own global lock.

## Limits

- Anonymous mappings are still eager.
- File-backed mappings are supported for VFS/block file descriptors; the
  page-cache path is used for VFS nodes.
- No `MAP_SHARED` file writeback, no `MAP_POPULATE`, no `mremap`.
- No readahead and no background writeback worker.
- `msync` does not force writeback of dirty cache pages for mmap (there are
  none for the supported private mapping case).
- VMAs are a simple list with linear lookup and no merge/coalesce.
- Page-fault resolution is serialized only by the mm lock; no SMP-specific
  VMA scalability work.
