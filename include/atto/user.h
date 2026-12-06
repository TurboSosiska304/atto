/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define USER_ARGS_MAX 16
#define USER_ARG_STRING 64

struct user_args {
  int argc;
  const char *argv[USER_ARGS_MAX];
  int envc;
  const char *envp[USER_ARGS_MAX];
  char strings[USER_ARGS_MAX * 2 * USER_ARG_STRING];
};

bool user_load_program(const char *path, const struct user_args *args,
                       uint64_t *cr3, uint64_t *entry, uint64_t *stack);
bool user_load_init(uint64_t *cr3, uint64_t *entry, uint64_t *stack);
bool user_init_exited(void);
void user_note_init_exit(void);
