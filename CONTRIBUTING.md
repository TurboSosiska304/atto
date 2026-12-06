# Contributing to atto

Thanks for your interest in atto. The project is at an early stage, so the
process below is intentionally lightweight and may evolve as the kernel grows.

## Before you start

- **Discuss large changes first.** Open an issue describing the problem and the
  proposed design before writing a lot of code. Small fixes and documentation
  improvements can go straight to a pull request.
- **Keep the scope small.** One logical change per pull request is much easier
  to review than a large mixed bag.
- **Be respectful.** Technical disagreement is fine; personal attacks are not.

## Development workflow

1. Fork the repository and create a topic branch from `main`.
2. Make your change, following the coding style below.
3. Build and test your change. Build and test instructions will be added once
   the first code and build system exist.
4. Commit with a clear message and open a pull request.
5. Address review comments. Maintainers may push small fixups to your branch
   or ask you to split the change.

## Coding style

atto follows the conventions of the Linux kernel, adapted where it makes sense:

- **Indentation:** tabs, displayed as 8 columns.
- **Line length:** keep lines within 80 columns where practical.
- **Braces:** K&R style — the opening brace stays on the same line, except for
  function definitions.
- **Naming:** `snake_case` for functions and variables, `UPPER_CASE` for macros
  and constants. Use short, descriptive names.
- **Comments:** prefer `/* ... */`. Explain *why* the code does something, not
  *what* it obviously does.
- **Headers:** keep interfaces minimal and documented. Do not include headers
  from higher layers into lower ones.
- **No unrelated changes.** Do not reformat or rename code outside the scope of
  your patch; it hides the real change.

When in doubt, match the surrounding code. Consistency with the file you are
editing matters more than personal preference.

## Commit messages

Use a short imperative subject line, optionally prefixed with the subsystem:

```
mm: add physical page allocator
fs: fix lookup of the root directory
docs: clarify build prerequisites
```

- Keep the subject under 72 characters.
- Separate the subject from the body with a blank line.
- In the body, explain the motivation and any non-obvious decisions.
- Reference issues where relevant (for example, `Fixes #12`).

## Sign-off

Contributions should be signed off to certify the
[Developer Certificate of Origin](https://developercertificate.org/). Use:

```sh
git commit -s
```

This adds a `Signed-off-by:` line with your name and email. By signing off you
confirm that you have the right to submit the contribution under the project's
license.

## Licensing

atto is licensed under the **Mozilla Public License 2.0** (MPL-2.0). By
submitting a contribution you agree that it is licensed under the same terms.

- Add the standard MPL-2.0 notice to new source files:

  ```c
  /* This Source Code Form is subject to the terms of the Mozilla Public
   * License, v. 2.0. If a copy of the MPL was not distributed with this
   * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
  ```

- Do not remove or alter existing license notices.
- Do not copy code under a license that is incompatible with MPL-2.0. If you
  want to reuse third-party code, mention it in the pull request so the license
  can be checked before merging.

## Reporting bugs

A useful bug report includes:

- the commit or version you tested;
- the platform: real hardware, an emulator, or a host port, with versions;
- steps to reproduce;
- expected and actual behavior;
- relevant logs, traces, or screenshots.

## Documentation

Documentation lives in `README.md`, `Documentation/`, and comments in the
source. Documentation fixes are welcome and follow the same pull request
process as code.
