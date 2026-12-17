# ext4

`fs/ext4.c` provides an initial ext4 driver staged from the ext2 codebase.

## Current scope

- Probes ext4 superblocks with ext4-specific incompat features (`EXTENTS`, `64BIT`, `FLEX_BG`).
- Mounts RW only when the journal is clean.
- Refuses mount with a clear `printk` reason when:
  - JBD2 journal load fails,
  - journal superblock indicates recovery is needed (`s_start != 0`),
  - `RECOVER` incompat feature is set.
- Supports extent-mapped inodes (depth 0/1) for read/write/allocation.
- Supports 64-bit group descriptor fields (`desc_size >= 64`) and larger inode sizes (`inode_size > 128`, extra inode bytes preserved on write).
- Uses JBD2 superblock validation for journal state.

## Supported feature set (strict allowlist)

- Compat: `HAS_JOURNAL`, `EXT_ATTR`, `RESIZE_INODE`
- Incompat: `FILETYPE`, `RECOVER` (only rejected at mount if recovery is needed/set), `EXTENTS`, `FLEX_BG`, `64BIT`
- Ro-compat: `SPARSE_SUPER`, `LARGE_FILE`, `EXTRA_ISIZE`

Rejected explicitly/unsupported: `METADATA_CSUM`, `DIR_INDEX`/htree, `HUGE_FILE`, `GDT_CSUM`, `BIGALLOC`, `QUOTA`, `READONLY`, `PROJECT`, `ORPHAN_PRESENT`, MMP, EA_INODE, DIRDATA, CSUM_SEED, LARGEDIR, inline data/encrypt/casefold/verity and unknown flags.

## Test image (supported subset)

```sh
mke2fs -q -F -b 1024 -I 256 -t ext4 \
  -O extent,filetype,sparse_super,large_file,extra_isize,has_journal,ext_attr,resize_inode,^metadata_csum,^64bit,^dir_index,^huge_file,^dir_nlink,^orphan_file,^flex_bg,^casefold,^encrypt,^verity,^ea_inode,^inline_data \
  image.img
```

## Limitations

- No full JBD2 replay or metadata transaction journaling yet (dirty journals are refused, not replayed).
- No metadata checksums (`METADATA_CSUM`).
- No htree indexed directories (`DIR_INDEX` / `EXT4_INDEX_FL` are rejected).
- Extent tree growth/split limited to depth 0/1.
- Not ext4 crash-consistency grade until JBD2 transactions/replay are implemented.
