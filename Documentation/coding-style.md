# Coding style

atto uses an **LLVM-style layout** with **C/Unix naming**. The layout is
machine-checkable and defined by the repository's `.clang-format`. Naming is
not enforced by the formatter and is checked during review.

The goal is a uniform, readable style that fits 80 columns, keeps diffs small,
and does not fight the C and POSIX conventions the kernel exposes.

## Rules

| Area | Rule |
| --- | --- |
| Indentation | two spaces per level, never tabs; nested blocks add two spaces |
| Line length | 80 columns where practical |
| Braces | attached: `{` on the same line as the statement or function signature |
| Single statements | braces may be omitted, with the statement on the next line |
| Comments | `/* ... */` for ordinary comments, `/** ... */` for API docs |
| Includes | module header, then project headers, then system headers |
| Functions and variables | `snake_case` |
| Constants and macros | `UPPER_CASE` |
| Types | lowercase `struct` names, e.g. `struct page` |
| Header guards | `#pragma once`, used consistently within a subsystem |

## Nested indentation

Every nesting level adds exactly two spaces:

```c
if (outer_condition) {
  if (middle_condition) {
    if (inner_condition) {
      do_work();
    }
  }
}
```

Do not align bodies under the opening parenthesis and do not use tabs:

```c
/* Avoid: four spaces, tabs, or visual alignment. */
if (condition) {
    do_work();
}
```

## Example

```c
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Decimal integer parsing.
 *
 * The kernel parses numbers in several places: command lines, sysfs-like
 * attributes, and mount options. They all share the same rules, so the
 * parser lives here instead of being copied around.
 */

#include <atto/errno.h>

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>

static inline bool is_digit(char c) {
  return c >= '0' && c <= '9';
}

/**
 * Parse an unsigned decimal integer.
 *
 * Leading whitespace is not accepted; callers that parse user input should
 * trim it first. A value that does not fit into an unsigned int is rejected
 * instead of being silently truncated.
 *
 * \param s input string, must start with a digit
 * \param value receives the parsed value on success
 * \param end if non-NULL, receives the first unparsed character
 *
 * \returns 0 on success, -EINVAL if \p s does not start with a digit, or
 * -ERANGE if the value overflows.
 */
int parse_uint(const char *s, unsigned int *value, const char **end) {
  unsigned long result = 0;
  const char *p = s;

  if (!is_digit(*p))
    return -EINVAL;

  do {
    unsigned int digit = *p - '0';

    if (result > (UINT_MAX - digit) / 10)
      return -ERANGE;

    result = result * 10 + digit;
    p++;
  } while (is_digit(*p));

  *value = result;
  if (end != NULL)
    *end = p;

  return 0;
}
```

What the example demonstrates:

- the MPL-2.0 notice and ordinary comments use `/* ... */`;
- the public API uses `/** ... */` with Doxygen commands (`\param`,
  `\returns`);
- project headers (`<atto/...>`) come before system headers, with a blank line
  between the groups;
- indentation is two spaces, and the opening brace is attached;
- a single simple statement may omit braces; the body stays on the next line;
- the function body uses early returns for errors, so the success path is not
  buried in nesting;
- names follow C/Unix conventions even though the layout follows LLVM.

## Tooling

Format changed files with the repository configuration:

```sh
clang-format -i path/to/file.c
```

Check formatting without modifying files:

```sh
clang-format --dry-run --Werror path/to/file.c
```

`clang-format` does not rename symbols or convert comment styles. Camel case,
abbreviations, comment delimiters, and the choice between `struct page` and
`struct page_table` are review concerns, not formatter concerns.

Formatting output changes between clang-format major versions. CI will pin a
version once the build system exists; use that version locally to avoid
unrelated formatting churn.
