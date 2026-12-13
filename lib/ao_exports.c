/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ao_exports.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/string.h>

/*
 * Explicit kernel export table for .ao modules.
 *
 * Rules:
 * - Only symbols listed here are visible to modules. Never scan kernel
 *   symbols or link arbitrary addresses by name.
 * - Every export must name a stable ABI tag ("atto-1" for ABI v1).
 * - Adding an export is an ABI surface decision: prefer small, deliberate
 *   primitives; document semantics and ownership; do not export internal
 *   helpers.
 * - Keep names stable once published.
 */
static const struct ao_export ao_exports[] = {
    {"printk", "atto-1", (uintptr_t)(void *)&printk},
    {"kmalloc", "atto-1", (uintptr_t)(void *)&kmalloc},
    {"kfree", "atto-1", (uintptr_t)(void *)&kfree},
};

const struct ao_export *ao_export_lookup(const char *name,
                                         const char *abi_tag) {
  size_t i;

  if (name == NULL || abi_tag == NULL) {
    return NULL;
  }
  for (i = 0; i < sizeof(ao_exports) / sizeof(ao_exports[0]); i++) {
    if (strcmp(ao_exports[i].name, name) == 0 &&
        strcmp(ao_exports[i].abi_tag, abi_tag) == 0) {
      return &ao_exports[i];
    }
  }
  return NULL;
}
