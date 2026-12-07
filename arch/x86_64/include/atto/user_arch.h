/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/compiler.h>

#include <stdint.h>

struct user_context {
  uint64_t rip;
  uint64_t rsp;
  uint64_t rflags;
  uint64_t rax;
  uint64_t rbx;
  uint64_t rbp;
  uint64_t r12;
  uint64_t r13;
  uint64_t r14;
  uint64_t r15;
  uint64_t rdi;
};

ATTO_NORETURN void enter_user_context(const struct user_context *context,
                                      uint64_t fs_base);
