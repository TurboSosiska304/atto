# ext3

`fs/ext3.c` provides a minimal ext3 driver staged from the ext2 codebase.

## Current scope

- Probes classic ext3 images (`HAS_JOURNAL` present, no extents/64bit).
- Mounts RW only when the journal is clean.
- Refuses mount with a clear `printk` reason when journal load fails, journal needs recovery (`s_start != 0`), or `RECOVER` is set.
- Uses JBD2 superblock validation for journal state.

## Supported feature set (strict allowlist)

- Compat: `HAS_JOURNAL`, `EXT_ATTR`
- Incompat: `FILETYPE`, `RECOVER` (dirty/recovery refused)
- Ro-compat: `SPARSE_SUPER`, `LARGE_FILE`

`DIR_INDEX`/htree and other unimplemented/unknown flags are rejected.

## Test image (supported subset)

```sh
mke2fs -q -F -b 1024 -I 128 -t ext3 \
  -O has_journal,filetype,sparse_super,large_file,ext_attr,^resize_inode,^metadata_csum,^64bit,^dir_index,^orphan_file,^huge_file,^dir_nlink,^extra_isize,^flex_bg,^quota,^project,^metadata_csum_seed \
  image.img
```

## Limitations

- No JBD2 replay or metadata transaction journaling yet (dirty journals refused).
- No htree indexed directories.
- Minimal ext3 slice; code is currently duplicated from ext2/ext4 for isolation.
