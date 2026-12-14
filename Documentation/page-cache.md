# Page cache

The page cache maps a stable `(owner, index)` pair to a physical page. An
owner is a filesystem identity that survives lookups: an inode object for
ext2/FAT32, a volume object for ISO9660, or a block device. `index` is the
byte offset divided by `ATTO_PAGE_SIZE` (4096 bytes).

## Model

- Pages are always 4 KiB. The filesystem loads a page and calls
  `page_cache_insert()`; the cache takes ownership of the physical page.
- `page_cache_lookup()` pins a page and moves it to the MRU end. Every lookup
  and insert must be paired with `page_cache_put()`.
- A cache entry is evictable only when it is unpinned and clean. Dirty pages
  stay until `page_cache_flush()` or owner writeback writes them back through
  the filesystem callback.
- When no clean page can be evicted, insert/reclaim tries to write back one
  dirty LRU page using the registered writeback callback. If writeback is not
  available or fails, insert fails with no page; the caller must handle that
  as `-ENOMEM`.
- `page_cache_invalidate()` and `page_cache_invalidate_owner()` drop clean,
  unpinned pages. `page_cache_drop_owner()`/`page_cache_drop_owner_from()`
  discard unpinned pages including dirty ones for cases where the data is no
  longer needed (truncate/unlink).

## Storage and locking

The core does not allocate metadata: the entry array and hash buckets are
provided by the caller. `mm/page_cache_kernel.c` allocates them from physical
pages and maps them through the direct map. Host tests provide `malloc`-backed
pages, which is why the core has no dependency on the slab or the physical
allocator.

One global spinlock protects the hash chains, the LRU list and the reference
counts. Map and free callbacks must not re-enter the same cache.
`page_cache_flush()` maps a page and calls the write callback outside the
lock. Dirty writeback uses a per-page dirty sequence so a concurrent
`page_cache_mark_dirty()` during writeback is not lost.

## Readahead

The core has `page_cache_readahead()` and a per-owner readahead state
(`struct page_cache_readahead`). It detects sequential access (consecutive
page indices) and prefetches a bounded window of subsequent pages through the
filesystem load callback. Prefetch stops at the file size and does not fail
the caller's read.

Runtime wiring is enabled in ext2, FAT32 and ISO9660 read paths. The hook runs
after the requested bytes from the current page have been copied into the
caller buffer and the page has been put. It passes the same owner (vnode),
page index, file-page count derived from the current file size, and the same
load callback/context used by the read. It does not change the caller buffer,
requested length, or file offset.

The previous attempt regressed ext2 reads in QEMU (a 7-byte read reached ext2
with correct arguments but the read path was disturbed by the prefetch hook).
The safe fix is to keep readahead as a post-copy side effect with the same
validated load context and owner key, not a change to the read control flow.

`Readahead` is exposed in `/proc/pagecache` and
`/sys/kernel/debug/page-cache/stats`. Host coverage exists in
`tests/test_page_cache.c`. `tools/page-cache-check.sh` proves the counter
increases on sequential ext2 reads in QEMU.

## Writeback

`page_cache_flush()` and `page_cache_flush_owner()` write dirty pages back
through a filesystem callback. The kernel registers a VFS writeback callback
that dispatches by `vfs_node->ops->writepage`.

A dedicated kernel thread (`pcache-wb`, created at boot) periodically flushes
dirty pages. This keeps the shared workqueue available for other deferred work.
`vfs_sync()` also flushes the page cache before filesystem-specific sync hooks.
`fsync` currently uses `vfs_sync()`. `close` flushes the vnode owner, and the
halt path syncs before printing the halting marker.

Counters exposed in `/proc/pagecache` and debugfs page-cache state:
`dirty`, `writebacks`, `writeback_errors`, plus the existing
hits/misses/insertions/evictions/flushes/readahead counters.

## Buffered writes

ext2 and FAT32 regular file writes are buffered through the page cache when
the cache is available:

- the write path ensures backing storage exists (ext2 blocks / FAT32 clusters);
- data is copied into the cached page and the page is marked dirty;
- file size/metadata is updated;
- reads see the updated cached data;
- dirty data is written back by the periodic worker, `sync`/`fsync`/`close`,
  or reclaim before eviction.

ext2 writeback writes only the valid range of the tail page (up to file size)
and does not extend i_size. FAT32 writeback writes cluster data within the
current file size.

ISO9660 remains read-only.

If the page cache is unavailable, ext2/FAT32 fall back to their direct
write-through paths.

## Limits / not implemented yet

- Per-owner or per-CPU locks; the global lock is a starting point.
- Dirty-page throttling / background writeback watermarks beyond the periodic
  worker and reclaim-triggered writeback.
- A dedicated writeback integration for metadata beyond existing
  filesystem-specific sync paths.
- Buffered/direct agreement tests beyond the ext2 QEMU check and host
  e2fsck/debugfs verification; FAT32 is buffered but the page-cache QEMU
  check currently validates ext2 only.
- Rename-overwrite cache invalidation is conservative but not a full VFS-level
  cache coherence policy.
- SMP reclaim/writeback tuning.
