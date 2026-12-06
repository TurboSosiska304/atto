/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

/**
 * Map a physical MMIO window into the kernel address space.
 *
 * The mapping is uncached and non-executable. Device memory is mapped once
 * during boot, before user address spaces are created, so every user page
 * table inherits the kernel mapping.
 *
 * \param physical first physical address of the window
 * \param size number of bytes to map
 *
 * \returns a kernel pointer to \p physical, or NULL on failure
 */
void *mmio_map(uint64_t physical, size_t size);
