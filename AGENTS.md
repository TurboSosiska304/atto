# atto workspace notes

atto is a standalone project. Keep it self-contained.

## Delegation

- Up to three subagents may run concurrently.
- Use the project agents in `.opencode/agents/`; they are configured with
  free `opencode-go` models (`iceman-contributor-free` and
  `subq-savant-1.4-free`).
- Run delegated work in a Git worktree under `.worktrees/`, never directly in
  the primary checkout. Create the worktree before launching the subagent.
- Subagents must not spawn further subagents.

## Build and test

- Build out of tree with CMake and Ninja.
- Boot the kernel in QEMU with the serial console on stdio.
- Treat compiler warnings as errors.
- Rust is limited to leaf modules behind a C ABI. Keep the kernel at least 80%
  C outside assembly and build files.

## Style

- Follow `CONTRIBUTING.md` and `Documentation/coding-style.md`.
- C11, two-space indentation, `/* ... */` comments, `snake_case`, 80 columns.
- Every new source file starts with the MPL-2.0 notice.
