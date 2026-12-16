# ext4

`fs/ext4.c` provides an ext4 driver staged from the ext2 codebase.

## Current scope

- Probes ext4 superblocks with ext4-specific incompat features (extents/64bit/flex_bg).
- Mounts RW when the journal is clean.
- Refuses mount with a clear error when JBD2 journal load fails or the journal needs recovery (`needs_recovery` / dirty journal).
- Supports extents (depth 0/1) for block mapping and allocation, including extent-flag inodes.
- Supports 64-bit group descriptor fields (`desc_size` >= 64) and larger inode sizes (`inode_size > 128`, extra inode bytes preserved on write).
- Uses JBD2 superblock detection (magic/sequence/start) for journal state.

## Not yet implemented / limits

- Full JBD2 transaction journaling for metadata updates and journal replay on dirty mounts.
- Metadata checksums (`METADATA_CSUM`) are refused.
- Extent tree growth beyond depth 1 and advanced extent split/merge cases.
- htree directory indexing (dir_index feature may be present; linear dir operations are used).
- Full ext4 test image/check script in this tree.

## Safety

The driver rejects unsupported incompatible/ro_compat feature combinations with explicit `printk` messages. Dirty journals are not replayed automatically yet; mount is refused to avoid corrupting metadata.
