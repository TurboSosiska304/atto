/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdint.h>

#define ATTO_STAT_DIR 1
#define ATTO_STAT_FILE 2
#define ATTO_STAT_BLOCK 3
#define ATTO_STAT_SYMLINK 4

struct atto_stat {
  uint64_t size;
  uint32_t mode;
  uint32_t uid;
  uint32_t gid;
  uint32_t type;
  uint32_t pad;
  uint64_t ino;
  uint64_t dev;
};
