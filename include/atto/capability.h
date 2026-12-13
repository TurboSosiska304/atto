/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/*
 * Process capability bits. atto uses a 64-bit mask (Linux uses bit indices in
 * the same range for the names we care about). Only the checks listed here are
 * enforced; unknown bits are preserved but have no kernel effect.
 */
#define ATTO_CAP_CHOWN 0
#define ATTO_CAP_DAC_OVERRIDE 1
#define ATTO_CAP_DAC_READ_SEARCH 2
#define ATTO_CAP_FOWNER 3
#define ATTO_CAP_KILL 5
#define ATTO_CAP_SETGID 6
#define ATTO_CAP_SETUID 7
#define ATTO_CAP_NET_ADMIN 12
#define ATTO_CAP_SYS_MODULE 16
#define ATTO_CAP_SYS_RAWIO 17
#define ATTO_CAP_SYS_ADMIN 21
#define ATTO_CAP_SYS_RESOURCE 24
#define ATTO_CAP_MAX_BIT 63

#define ATTO_CAP_BIT(n) (UINT64_C(1) << (n))

#define ATTO_CAP_MASK_CHOWN ATTO_CAP_BIT(ATTO_CAP_CHOWN)
#define ATTO_CAP_MASK_DAC_OVERRIDE ATTO_CAP_BIT(ATTO_CAP_DAC_OVERRIDE)
#define ATTO_CAP_MASK_DAC_READ_SEARCH ATTO_CAP_BIT(ATTO_CAP_DAC_READ_SEARCH)
#define ATTO_CAP_MASK_FOWNER ATTO_CAP_BIT(ATTO_CAP_FOWNER)
#define ATTO_CAP_MASK_KILL ATTO_CAP_BIT(ATTO_CAP_KILL)
#define ATTO_CAP_MASK_SETGID ATTO_CAP_BIT(ATTO_CAP_SETGID)
#define ATTO_CAP_MASK_SETUID ATTO_CAP_BIT(ATTO_CAP_SETUID)
#define ATTO_CAP_MASK_NET_ADMIN ATTO_CAP_BIT(ATTO_CAP_NET_ADMIN)
#define ATTO_CAP_MASK_SYS_MODULE ATTO_CAP_BIT(ATTO_CAP_SYS_MODULE)
#define ATTO_CAP_MASK_SYS_RAWIO ATTO_CAP_BIT(ATTO_CAP_SYS_RAWIO)
#define ATTO_CAP_MASK_SYS_ADMIN ATTO_CAP_BIT(ATTO_CAP_SYS_ADMIN)
#define ATTO_CAP_MASK_SYS_RESOURCE ATTO_CAP_BIT(ATTO_CAP_SYS_RESOURCE)

#define ATTO_CAP_ALL UINT64_MAX

struct atto_cap_set {
  uint64_t effective;
  uint64_t permitted;
  uint64_t inheritable;
};

/*
 * File capability metadata. atto has no xattr support in its VFS, so file
 * capabilities are stored in a small in-memory side table keyed by absolute
 * path. The table can be populated at boot or via SYS_atto_setfcap (gated by
 * CAP_SYS_ADMIN). This is intentionally explicit and documented, not a fake
 * xattr implementation.
 */
struct atto_file_cap {
  uint64_t permitted;
  uint64_t inheritable;
  uint8_t effective;
};

int cap_file_set(const char *path, const struct atto_file_cap *cap);
bool cap_file_get(const char *path, struct atto_file_cap *cap);
int cap_file_clear(const char *path);
void cap_apply_exec(const struct atto_file_cap *file_cap,
                    uint64_t old_permitted, uint64_t old_inheritable,
                    uint64_t *new_effective, uint64_t *new_permitted,
                    uint64_t *new_inheritable);

static inline bool atto_cap_has(uint64_t set, unsigned int cap) {
  if (cap > ATTO_CAP_MAX_BIT)
    return false;
  return (set & ATTO_CAP_BIT(cap)) != 0;
}

static inline uint64_t atto_cap_bounding_set(void) {
  return ATTO_CAP_MASK_CHOWN | ATTO_CAP_MASK_DAC_OVERRIDE |
         ATTO_CAP_MASK_DAC_READ_SEARCH | ATTO_CAP_MASK_FOWNER |
         ATTO_CAP_MASK_KILL | ATTO_CAP_MASK_SETGID | ATTO_CAP_MASK_SETUID |
         ATTO_CAP_MASK_NET_ADMIN | ATTO_CAP_MASK_SYS_MODULE |
         ATTO_CAP_MASK_SYS_RAWIO | ATTO_CAP_MASK_SYS_ADMIN |
         ATTO_CAP_MASK_SYS_RESOURCE;
}
