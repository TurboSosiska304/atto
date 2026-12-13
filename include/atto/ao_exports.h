/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

struct ao_export {
  const char *name;
  const char *abi_tag;
  uintptr_t addr;
};

/*
 * Resolve a symbol from the explicit kernel export table.
 *
 * Only symbols listed in this table are visible to .ao modules. The loader
 * must never scan arbitrary kernel symbols.
 */
const struct ao_export *ao_export_lookup(const char *name, const char *abi_tag);
