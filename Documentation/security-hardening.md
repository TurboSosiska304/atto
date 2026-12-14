# Security hardening (0.5.0)

This document records the hardening state of the 0.5.0 tree.

## Kernel stack guard pages

Kernel task stacks are allocated as `TASK_STACK_PAGES` physical pages and
mapped into a dedicated kernel virtual range at `KSTACK_VA_BASE`
(`0xFFFFFFFF40000000`, PML4 511 / PDPT 509, inside the shared kernel-half
page tables). Each stack slot contains one unmapped guard page at the low
virtual address followed by the mapped stack pages. The stack pointer uses the
dedicated VA mapping, so a kernel stack overflow faults on the unmapped guard
page.

The mapping is installed in `paging_kernel_cr3()`; because the PDPT/PML4 kernel
entries are shared across address spaces, the guard mapping is visible in every
address space. The boot self-check `sched_check_stack_guard()` confirms that
the guard VA is not present and the first stack page is mapped.

Limitations:

- The boot/limine entry stack is not a scheduled task stack and is not covered
  by this guard.
- Physical stack pages remain reachable through the Limine HHDM; the guard is
  enforced on the stack VA used by the scheduler.
- The VA window has `KSTACK_MAX_SLOTS` (256) slots.

## W^X

`paging_enforce_kernel_wx()` tightens kernel image permissions after the
physical allocator is ready:

- `.text`: executable, not writable (`PAGING_WRITABLE` cleared).
- `.rodata`: read-only, not executable (`PAGING_NO_EXECUTE` set).
- `.data`/`.bss`: writable, not executable (`PAGING_NO_EXECUTE` set).

`paging_check_kernel_wx()` walks those ranges and panics if any mapped 4KB or
2MB leaf is both writable and executable. The boot marker is
`atto: wx self-check ok`.

Kernel task stacks are mapped with `PAGING_NO_EXECUTE | PAGING_WRITABLE`.
`.ao` module loading protects allocated sections after copy/relocation:
executable sections lose `PAGING_WRITABLE|PAGING_NO_EXECUTE` (RX), writable
sections get `PAGING_NO_EXECUTE`, read-only sections get `PAGING_NO_EXECUTE`
and lose `PAGING_WRITABLE` (`lib/ao_loader.c`).

Limitations:

- The Limine HHDM is not rewritten by this pass. It may contain writable+
  executable huge-page mappings established by the bootloader. Splitting and
  rewriting the full HHDM is deferred; the self-check covers the main kernel
  image ranges.
- If a module is loaded into a direct-map huge page, `paging_protect_page_in`
  now splits 2MB pages; 1GB huge pages are not split and protection fails
  closed by returning false (the loader logs/continues as before).

## User-copy audit

User pointers are validated before dereference:

- `arch/x86_64/kernel/syscall.c` uses `valid_user_pointer()` for buffers and
  `copy_user_string()` for NUL-terminated paths/names. `copy_user_string()`
  bounds reads by `USER_ADDRESS_LIMIT` and copies under `stac/clac`.
- Syscall output buffers are copied under `stac/clac` after range validation.
- `kernel/sched.c` signal-frame delivery/restore uses `copy_to_user()` /
  `copy_from_user()` which validate range and use `stac/clac`.
- `task_clone_current()` validates CLONE_PARENT_SETTID/CHILD_SETTID and
  `clear_child_tid` addresses against `USER_ADDRESS_LIMIT` before `stac/clac`
  writes. Invalid optional TID pointers are ignored as a safe no-op.
- `task_exit_thread()` validates and clears `clear_child_tid` under
  `stac/clac` before the futex wake.
- `user.c` copies program/stack data into user-mapped pages via the kernel
  direct-map alias of the destination physical pages, not by dereferencing user
  virtual pointers.

The repeatable audit script is `tools/usercopy-audit.sh`. It checks for raw
user-pointer dereferences in syscall.c and prints the intentional access
classes listed above.

## File capabilities

File capabilities remain an in-memory side table keyed by path (see
`kernel/capability.c`). They are not persistent and there is no xattr/on-disk
format in 0.5.0.

## Checks

- `tools/security-check.sh` asserts the stack-protector compile flag and the
  boot markers `atto: kstack guard ok` and `atto: wx self-check ok`, then runs
  the userspace security test.
- `tools/usercopy-audit.sh` performs the static user-copy audit.
