/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * Allocate a physically contiguous, zeroed DMA buffer.
 *
 * The returned pointer is a kernel virtual address in the HHDM. The device
 * receives \p physical. The buffer must be released with dma_free() and the
 * same size.
 *
 * \param size requested size in bytes
 * \param physical receives the physical address, may be NULL
 *
 * \returns the buffer, or NULL on failure
 */
void *dma_alloc(size_t size, uint64_t *physical);

/**
 * Free a buffer returned by dma_alloc().
 *
 * \param pointer buffer to free
 * \param size size that was passed to dma_alloc()
 */
void dma_free(void *pointer, size_t size);

/*
 * Allocate from a fixed boot-carved low (<4GiB) DMA pool.
 * Bump allocator, no free. Returns NULL on exhaustion or if no pool exists.
 */
void *dma_alloc_low32(size_t size, size_t align, uint64_t *physical);
bool dma_low32_available(void);
