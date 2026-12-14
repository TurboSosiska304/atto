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

One global spinlock protects the hash chains, the LRU list and the reference
counts. Map and free callbacks must not re-enter the same cache.
`page_cache_flush()` maps a page and calls the write callback outside the
lock.

## Readahead

The core has `page_cache_readahead()` and a per-owner readahead state
(`struct page_cache_readahead`). It detects sequential access (consecutive
page indices) and prefetches a bounded window of subsequent pages through the
filesystem load callback. Prefetch stops at the file size and does not fail
the caller's read.

`Readahead` is exposed in `/proc/pagecache` and
`/sys/kernel/debug/page-cache/stats`. Host coverage exists in
`tests/test_page_cache.c`.

Runtime wiring into the ext2/FAT32/ISO9660 read path is not merged in this
worktree yet: an integration attempt regressed ext2 reads in QEMU and was
reverted pending a safe hook point.

## Writeback

`page_cache_flush()` exists and can write dirty pages back through a
filesystem callback. The kernel currently has no writeback worker, no dirty
threshold/periodic trigger, and no dirty-page production path from normal
file writes.

ext2 and FAT32 file writes are still write-through: the write path updates
the on-disk blocks and then updates any already-cached page copy in place.
Cached pages are left clean. A sync/flush path therefore has no dirty
file-data pages to write back for these filesystems today. This is
intentional for coherency but means true buffered writeback is not wired.

## Not implemented yet

- Runtime readahead wiring in ext2/FAT32/ISO9660 read paths.
- Writeback worker (workqueue), dirty threshold/periodic flush, and dirty
  writeback error accounting.
- Buffered write caching for ext2/FAT32 (writes are write-through).
- Per-owner or per-CPU locks; the global lock is a starting point.
- Dirty-page throttling.
- Buffered versus direct read agreement test beyond the current write-through
  behavior.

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

The core, its kernel glue, host tests and ext2/FAT32/ISO9660 integration now
exist on `0.5/page-cache`. `/proc/pagecache` and debugfs expose the counters,
and `tools/page-cache-check.sh` proves hits on a real ext2 file. Demand
paging is done for private file mappings. Readahead runtime wiring and the
writeback worker remain the next milestones.
