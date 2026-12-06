# Contributing to atto

Thanks for your interest in atto. The project is at an early stage, so the best
time to shape its architecture is now. This document describes how to propose
changes, how to prepare patches, and what conventions the code follows.

All communication — issues, pull requests, commit messages, code comments, and
documentation — is in English.

## Before you start

- **Discuss significant changes first.** Open an issue describing the problem
  and the proposed design before writing a large patch. Kernel interfaces are
  hard to change later.
- **Keep changes focused.** One logical change per pull request. Refactoring and
  behavior changes belong in separate patches.
- **Read the surrounding code.** Match the style and structure of the subsystem
  you are touching. When in doubt, ask.
- **Be respectful.** Technical disagreement is fine; personal attacks are not.

## Workflow

1. Fork the repository and create a topic branch from `mainline`:

   ```sh
   git switch -c mm/slab-allocator
   ```

   Use a short `subsystem/topic` name, for example `arch/x86_64-boot`,
   `fs/vfs-mount`, `docs/porting-guide`.

2. Make your changes, build, and test them.

3. Commit with a clear message and a sign-off (see below).

4. Open a pull request against `mainline`. Describe:

   - **what** the change does;
   - **why** it is needed;
   - **how** it was tested;
   - any open questions or follow-up work.

5. Address review comments by pushing additional commits. Do not force-push
   during review unless a maintainer asks you to.

## Commit messages

Follow the usual kernel conventions:

- Subject line: imperative mood, no trailing period, at most 72 characters,
  optionally prefixed with the subsystem, e.g. `mm: add slab allocator`.
- Separate the subject from the body with a blank line.
- Body: explain the motivation and the reasoning, not just what the diff does.
  Wrap at 72 columns.
- Reference related issues where useful, e.g. `Closes: #12`.

Example:

```text
mm: add a buddy page allocator

The kernel needs a way to allocate and free physical pages. Implement a
buddy allocator with order-based free lists and per-zone locking. This is
the first step toward the slab allocator for kernel objects.

Signed-off-by: Jane Doe <jane@example.com>
```

## Developer Certificate of Origin

Every commit must be signed off, certifying the
[Developer Certificate of Origin 1.1](https://developercertificate.org/):

```sh
git commit -s
```

This adds a trailer in the form:

```text
Signed-off-by: Your Name <you@example.com>
```

By signing off you confirm that you wrote the change, or otherwise have the
right to submit it under the project's license.

## Coding style

atto uses an **LLVM-style layout** with **C/Unix naming**. The layout is
enforced by the repository's `.clang-format`; the naming convention is enforced
during review. See [Documentation/coding-style.md](Documentation/coding-style.md)
for a complete example.

- **Language:** C11. GNU extensions only where they provide a clear benefit and
  are supported by every target compiler.
- **Indentation:** two spaces per level. Never use tabs.
- **Line length:** 80 columns where practical. Long strings and tables may
  exceed this.
- **Braces:** attached, LLVM/K&R style: the opening brace stays on the same
  line for functions and control statements, and the closing brace goes on its
  own line.
- **Single statements:** a single simple statement may omit braces and goes on
  the next line. Use braces when the body contains more than one statement, a
  declaration, or a comment. Never put a control statement and its body on the
  same line.
- **Naming:** `snake_case` for functions and variables, `UPPER_CASE` for
  constants and macros. Types are lowercase `struct` names (`struct page`);
  use `_t` only for truly opaque handles.
- **Comments:** use `/* ... */` for ordinary comments and `/** ... */` for API
  documentation in Doxygen style (`\param`, `\returns`). Explain *why*, not
  *what*. Document invariants, locking rules, and ownership at the declaration
  site.
- **Include order:** project headers (`<atto/...>`) first, then system headers
  (`<stdbool.h>`, ...). Sort each group and separate groups with a blank line.
  Keep the module's own header in the project group.
- **Headers:** include what you use. Every header must be self-contained and
  guarded with `#pragma once` (or an include guard, consistently within a
  subsystem).
- **Functions:** keep them small and single-purpose. Declare internal helpers
  `static`. Use `bool` and `true`/`false` from `<stdbool.h>`.
- **Errors:** return negative `errno` values from functions that can fail.
  Check every allocation and every error path; never ignore a failure silently.
- **No magic numbers.** Give constants a name and a comment.
- **Formatting:** run `clang-format -i` on the files you change and check them
  with `clang-format --dry-run --Werror`. Do not reformat unrelated code in a
  functional patch. CI will pin a clang-format version; use that version to
  avoid formatting churn.

## License headers

Every new source and header file must start with the MPL-2.0 notice:

```c
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
```

Do not remove or alter existing license and copyright notices. Do not copy code
under a license that is incompatible with MPL-2.0; if you want to reuse
third-party code, read [Documentation/third-party.md](Documentation/third-party.md)
and mention it in the pull request so the license can be checked before
merging.

## Third-party code

Permissive code (BSD-2-Clause, BSD-3-Clause, MIT, ISC, Apache-2.0, and similar)
may be linked into the kernel when its notices are preserved. Keep it in its
own directory, keep the full license text under `LICENSES/`, and record the
upstream source and modifications in a `README.atto`. GPL-only and LGPL code
must not be copied into the kernel. See
[Documentation/third-party.md](Documentation/third-party.md) for the complete
policy.

## Testing

There is no test harness yet. Once code lands, expect the following:

- **Build tests** for every supported architecture and configuration.
- **Boot tests** in QEMU for each architecture, checking that the kernel reaches
  a known marker and shuts down cleanly.
- **Unit tests** for architecture-independent code such as allocators, data
  structures, and parsers.
- **Static analysis** and warnings-as-errors builds.
- **Formatting checks** with `clang-format --dry-run --Werror` for changed C
  sources and headers.

A change that cannot be tested must say so explicitly in the pull request.

## Documentation

- User-facing and developer documentation lives in `Documentation/`.
- Subsystem design notes belong next to the code they describe or in
  `Documentation/`, not in commit messages alone.
- Update documentation in the same pull request as the change it describes.

## Review process

- A pull request needs approval from at least one maintainer before merging.
- Reviewers check correctness, portability, locking, error handling, and style.
- Address every comment, either with a change or with a reasoned reply.
- Maintainers may ask to split a large change into a series of smaller patches.

## Reporting bugs

Include:

- the architecture and platform (real hardware, QEMU, host port);
- the exact revision or commit hash;
- build configuration and toolchain versions;
- a minimal reproduction, and the full serial log or backtrace if available.

## License

By contributing, you agree that your contributions are licensed under the
Mozilla Public License 2.0, as described in [LICENSE](LICENSE).
