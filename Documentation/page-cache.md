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
  stay until `page_cache_flush()` calls the filesystem's write callback.
  When the cache is full and every page is pinned or dirty, insert fails with
  no page; the caller must handle that as `-ENOMEM`.
- `page_cache_invalidate()` and `page_cache_invalidate_owner()` drop clean,
  unpinned pages. Dirty pages are not silently discarded.

## Storage and locking

The core does not allocate metadata: the entry array and hash buckets are
provided by the caller. `mm/page_cache_kernel.c` allocates them from physical
pages and maps them through the direct map. Host tests provide `malloc`-backed
pages, which is why the core has no dependency on the slab or the physical
allocator.

One global spinlock protects the hash chains, LRU list and reference counts.
Map and free callbacks must not re-enter the same cache. `page_cache_flush()`
maps a page and calls the write callback outside the lock.

## Not implemented yet

- Read-ahead and a background writeback worker.
- Per-owner or per-CPU locks; the global lock is a 0.5.0 starting point.
- Dirty-page throttling and writeback error tracking.
- Partial-page reads: callers copy the requested range out of a full page.

## Integration plan

1. `ext2`: serve `ext2_read_op` from the cache, keyed by the cached vnode and
   file page, with a load callback that reads the file's blocks. Mark dirty
   pages on buffered writes and flush through `ext2_write_op`.
2. FAT32: same shape, with cluster-chain reads and the existing directory
   cache left separate for now.
3. ISO9660: read-only, cache extents; invalidation is a no-op because the
   volume cannot change.
4. `mmap`: file-backed mappings become cache pages instead of eagerly copied
   private pages; `msync` flushes dirty pages.
5. Reclaim: the LRU tail feeds a reclaim worker; the global cache exposes
   counters through debugfs.

The first commit only lands the core, its kernel glue and host tests. Filesystem
integration is the next milestone and must keep every existing QEMU check
green.
