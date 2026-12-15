# Linux x86_64 syscall ABI

The authoritative ABI document is
[`Documentation/syscall-abi.md`](syscall-abi.md).

It defines the implemented Linux x86_64 syscall numbers, struct layouts,
`-errno` conventions, known deviations, and the versioning/freeze policy for
syscalls, `.ao` (v1) and `.apkg` (v1).

`include/atto/syscall_abi.h` remains the source of truth for numbers and
C struct definitions.
