/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "iwm_atto_compat.h"

#include <atto/phys.h>

void *iwm_atto_dma_alloc(size_t size, size_t align, bus_dmamap_t *map) {
  void *p;

  (void)align;
  p = dma_alloc(size, NULL);
  if (p == NULL)
    return NULL;
  if (map != NULL) {
    map->_dm_seg_store.ds_addr = virt_to_phys(p);
    map->_dm_seg_store.ds_len = size;
    map->dm_segs = &map->_dm_seg_store;
    map->dm_nsegs = 1;
    map->dm_mapsize = size;
    map->_dm_vaddr = p;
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

int iwm_bus_dmamap_create(bus_dma_tag_t tag, bus_size_t size, int nsegments,
                          bus_size_t maxsegsz, bus_size_t boundary, int flags,
                          bus_dmamap_t *dmamp) {
  bus_dmamap_t map;

  (void)tag;
  (void)size;
  (void)nsegments;
  (void)maxsegsz;
  (void)boundary;
  (void)flags;
  if (dmamp == NULL)
    return EINVAL;
  map = (bus_dmamap_t)kmalloc(sizeof(*map));
  if (map == NULL)
    return ENOMEM;
  memset(map, 0, sizeof(*map));
  map->dm_segs = &map->_dm_seg_store;
  *dmamp = map;
  return 0;
}

void iwm_bus_dmamap_destroy(bus_dma_tag_t tag, bus_dmamap_t map) {
  (void)tag;
  if (map != NULL)
    kfree(map);
}

int iwm_bus_dmamap_load(bus_dma_tag_t tag, bus_dmamap_t map, void *buf,
                        bus_size_t buflen, void *p, int flags) {
  (void)tag;
  (void)p;
  (void)flags;
  if (map == NULL || buf == NULL)
    return EINVAL;
  map->_dm_seg_store.ds_addr = virt_to_phys(buf);
  map->_dm_seg_store.ds_len = buflen;
  map->dm_segs = &map->_dm_seg_store;
  map->dm_nsegs = 1;
  map->dm_mapsize = buflen;
  map->_dm_vaddr = buf;
  return 0;
}

void iwm_bus_dmamap_unload(bus_dma_tag_t tag, bus_dmamap_t map) {
  (void)tag;
  if (map == NULL)
    return;
  map->dm_nsegs = 0;
  map->dm_mapsize = 0;
  map->_dm_vaddr = NULL;
}

void iwm_bus_dmamap_sync(bus_dma_tag_t tag, bus_dmamap_t map, bus_addr_t offset,
                         bus_size_t len, int ops) {
  (void)tag;
  (void)map;
  (void)offset;
  (void)len;
  (void)ops;
  /* x86 DMA is coherent for our use; barrier only. */
  __asm__ volatile("" ::: "memory");
}

#define IWM_ATTO_DMA_MAX 64
static struct {
  uint64_t phys;
  void *vaddr;
  size_t size;
  int used;
} iwm_dma_regs[IWM_ATTO_DMA_MAX];

static void iwm_dma_reg_add(uint64_t phys, void *vaddr, size_t size) {
  int i;
  for (i = 0; i < IWM_ATTO_DMA_MAX; i++) {
    if (!iwm_dma_regs[i].used) {
      iwm_dma_regs[i].phys = phys;
      iwm_dma_regs[i].vaddr = vaddr;
      iwm_dma_regs[i].size = size;
      iwm_dma_regs[i].used = 1;
      return;
    }
  }
}

static void *iwm_dma_reg_find(uint64_t phys, size_t *size_out) {
  int i;
  for (i = 0; i < IWM_ATTO_DMA_MAX; i++) {
    if (iwm_dma_regs[i].used && iwm_dma_regs[i].phys == phys) {
      if (size_out != NULL)
        *size_out = iwm_dma_regs[i].size;
      return iwm_dma_regs[i].vaddr;
    }
  }
  return NULL;
}

static void iwm_dma_reg_remove(uint64_t phys) {
  int i;
  for (i = 0; i < IWM_ATTO_DMA_MAX; i++) {
    if (iwm_dma_regs[i].used && iwm_dma_regs[i].phys == phys) {
      iwm_dma_regs[i].used = 0;
      iwm_dma_regs[i].vaddr = NULL;
      return;
    }
  }
}

int iwm_bus_dmamem_alloc(bus_dma_tag_t tag, bus_size_t size,
                         bus_size_t alignment, bus_size_t boundary,
                         bus_dma_segment_t *segs, int nsegs, int *rsegs,
                         int flags) {
  uint64_t phys = 0;
  void *p;
  (void)tag;
  (void)alignment;
  (void)boundary;
  (void)flags;
  if (segs == NULL || rsegs == NULL || nsegs < 1)
    return EINVAL;
  p = dma_alloc_low32((size_t)size, (size_t)(alignment ? alignment : 4096),
                      &phys);
  if (p == NULL)
    p = dma_alloc((size_t)size, &phys);
  if (p == NULL)
    return ENOMEM;
  segs[0].ds_addr = phys;
  segs[0].ds_len = size;
  *rsegs = 1;
  iwm_dma_reg_add(phys, p, (size_t)size);
  return 0;
}

void iwm_bus_dmamem_free(bus_dma_tag_t tag, bus_dma_segment_t *segs,
                         int nsegs) {
  void *v;
  size_t sz = 0;
  (void)tag;
  if (segs == NULL || nsegs < 1)
    return;
  v = iwm_dma_reg_find(segs[0].ds_addr, &sz);
  if (v != NULL) {
    iwm_dma_reg_remove(segs[0].ds_addr);
    dma_free(v, sz);
  }
}

int iwm_bus_dmamem_map(bus_dma_tag_t tag, bus_dma_segment_t *segs, int nsegs,
                       size_t size, void **kvap, int flags) {
  void *v;
  (void)tag;
  (void)nsegs;
  (void)size;
  (void)flags;
  if (segs == NULL || kvap == NULL)
    return EINVAL;
  v = iwm_dma_reg_find(segs[0].ds_addr, NULL);
  if (v == NULL)
    return EINVAL;
  *kvap = v;
  return 0;
}

void iwm_bus_dmamem_unmap(bus_dma_tag_t tag, void *kva, size_t size) {
  (void)tag;
  (void)kva;
  (void)size;
  /* memory owned via bus_dmamem_free */
}
