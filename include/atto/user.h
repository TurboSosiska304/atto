/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

bool user_load_program(const char *path, uint64_t *cr3, uint64_t *entry,
                       uint64_t *stack);
bool user_load_init(uint64_t *cr3, uint64_t *entry, uint64_t *stack);
bool user_init_exited(void);
void user_note_init_exit(void);
