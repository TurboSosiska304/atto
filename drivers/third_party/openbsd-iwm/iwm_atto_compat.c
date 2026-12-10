/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "iwm_atto_compat.h"

void *iwm_atto_dma_alloc(size_t size, size_t align, bus_dmamap_t *map) {
  void *p;

  (void)align;
  p = dma_alloc(size, map != NULL ? &map->seg.ds_addr : NULL);
  if (p == NULL)
    return NULL;
  if (map != NULL) {
    map->map = p;
    map->seg.ds_len = size;
    map->nsegs = 1;
    map->size = size;
  }
  return p;
}

void iwm_atto_dma_free(void *ptr, size_t size, bus_dmamap_t *map) {
  (void)map;
  dma_free(ptr, size);
}

void iwm_atto_delay_us(uint32_t us) {
  volatile uint32_t i;
  volatile uint32_t loops = us * 20U;

  for (i = 0; i < loops; i++)
    cpu_relax();
}
