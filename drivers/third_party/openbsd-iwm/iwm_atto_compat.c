/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "iwm_atto_compat.h"

#include <atto/phys.h>

#include <stdarg.h>

void *iwm_atto_dma_alloc(size_t size, size_t align, bus_dmamap_t map) {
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
                       size_t size, caddr_t *kvap, int flags) {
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
  *kvap = (caddr_t)v;
  return 0;
}

void iwm_bus_dmamem_unmap(bus_dma_tag_t tag, void *kva, size_t size) {
  (void)tag;
  (void)kva;
  (void)size;
  /* memory owned via bus_dmamem_free */
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
  va_list ap;
  size_t i = 0;
  const char *p = fmt;

  if (buf == NULL || size == 0)
    return 0;
  va_start(ap, fmt);
  while (*p != '\0' && i + 1 < size) {
    if (*p != '%') {
      buf[i++] = *p++;
      continue;
    }
    p++;
    {
      int pad_zero = 0;
      int width = 0;
      if (*p == '0') {
        pad_zero = 1;
        p++;
      }
      while (*p >= '0' && *p <= '9') {
        width = width * 10 + (*p - '0');
        p++;
      }
      if (*p == 'u') {
        unsigned int v = va_arg(ap, unsigned int);
        char tmp[16];
        int n = 0;
        if (v == 0)
          tmp[n++] = '0';
        while (v > 0 && n < 16) {
          tmp[n++] = (char)('0' + (v % 10U));
          v /= 10U;
        }
        while (pad_zero && n < width && n < 16)
          tmp[n++] = '0';
        while (n-- > 0 && i + 1 < size)
          buf[i++] = tmp[n];
        p++;
      } else if (*p == 'x') {
        unsigned int v = va_arg(ap, unsigned int);
        char tmp[16];
        int n = 0;
        if (v == 0)
          tmp[n++] = '0';
        while (v > 0 && n < 16) {
          int d = (int)(v & 0xfU);
          tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + (d - 10));
          v >>= 4;
        }
        while (pad_zero && n < width && n < 16)
          tmp[n++] = '0';
        while (n-- > 0 && i + 1 < size)
          buf[i++] = tmp[n];
        p++;
      } else if (*p == 's') {
        const char *sv = va_arg(ap, const char *);
        if (sv == NULL)
          sv = "(null)";
        while (*sv != '\0' && i + 1 < size)
          buf[i++] = *sv++;
        p++;
      } else if (*p == '%') {
        buf[i++] = '%';
        p++;
      } else {
        buf[i++] = '%';
        if (*p != '\0' && i + 1 < size)
          buf[i++] = *p++;
      }
    }
  }
  va_end(ap);
  buf[i] = '\0';
  return (int)i;
}

int tsleep_nsec(const void *ident, int priority, const char *wmesg,
                uint64_t nsec) {
  /*
   * Bounded delay helper (NOT full OpenBSD sleep/wakeup semantics).
   * Used only as bring-up compromise: returns after bounded delay.
   * Hardware-path callers that require true condition-wakeup must be
   * converted to explicit polling loops. Documented in README.atto.
   */
  uint32_t us;
  (void)ident;
  (void)priority;
  (void)wmesg;
  if (nsec == INFSLP)
    nsec = SEC_TO_NSEC(1);
  us = (uint32_t)(nsec / 1000ULL);
  if (us == 0)
    us = 1;
  iwm_atto_delay_us(us);
  return 0;
}

void wakeup(const void *ident) {
  (void)ident;
  /* No-op: paired with bounded-delay tsleep_nsec compromise. */
}

#include <atto/vfs.h>

int loadfirmware(const char *name, u_char **bufp, size_t *buflen) {
  char path[128];
  struct vfs_node *node;
  size_t n;
  size_t i;
  uint8_t *buf;
  int r;

  if (bufp == NULL || buflen == NULL || name == NULL)
    return EINVAL;
  *bufp = NULL;
  *buflen = 0;

  /* try name as-is, then /lib/firmware/name */
  node = vfs_lookup(name);
  if (node == NULL) {
    const char *prefix = "/lib/firmware/";
    n = 0;
    while (prefix[n] != '\0' && n + 1 < sizeof(path)) {
      path[n] = prefix[n];
      n++;
    }
    i = 0;
    while (name[i] != '\0' && n + 1 < sizeof(path))
      path[n++] = name[i++];
    path[n] = '\0';
    node = vfs_lookup(path);
  }
  if (node == NULL || node->type != VFS_FILE)
    return ENOENT;

  buf = (uint8_t *)kmalloc((size_t)node->size);
  if (buf == NULL)
    return ENOMEM;
  r = vfs_read(node, buf, (size_t)node->size, 0);
  if (r < 0 || (size_t)r != (size_t)node->size) {
    kfree(buf);
    return EIO;
  }
  *bufp = buf;
  *buflen = (size_t)node->size;
  return 0;
}

#include <atto/irq.h>
#include <atto/pci.h>

int iwm_pci_matchbyid(struct pci_attach_args *pa, const struct pci_matchid *ids,
                      int nent) {
  int i;
  uint16_t vid;
  uint16_t pid;

  if (pa == NULL || ids == NULL)
    return 0;
  vid = (uint16_t)(pa->pa_id & 0xffffu);
  pid = (uint16_t)((pa->pa_id >> 16) & 0xffffu);
  for (i = 0; i < nent; i++) {
    if ((uint16_t)ids[i].pm_vid == vid && (uint16_t)ids[i].pm_pid == pid)
      return 1;
  }
  return 0;
}

int iwm_pci_mapreg_map(struct pci_attach_args *pa, int reg, int type, int flags,
                       bus_space_tag_t *tagp, bus_space_handle_t *handlep,
                       bus_addr_t *basep, bus_size_t *sizep,
                       bus_size_t maxsize) {
  const struct pci_device *pdev;
  uint8_t bar;
  size_t sz = 0;
  void *v;

  (void)type;
  (void)flags;
  (void)maxsize;
  if (pa == NULL || pa->pa_atto_dev == NULL)
    return EINVAL;
  pdev = pa->pa_atto_dev;
  bar = (uint8_t)((reg - 0x10) / 4);
  v = pci_map_bar(pdev, bar, &sz);
  if (v == NULL)
    return ENODEV;
  if (tagp != NULL)
    *tagp = 0;
  if (handlep != NULL)
    *handlep = (bus_space_handle_t)(uintptr_t)v;
  if (basep != NULL)
    *basep = (bus_addr_t)pdev->bar[bar];
  if (sizep != NULL)
    *sizep = (bus_size_t)sz;
  return 0;
}

static void iwm_intr_trampoline(void *ctx) {
  struct iwm_intr_handle *ih = (struct iwm_intr_handle *)ctx;

  if (ih != NULL && ih->func != NULL)
    (void)ih->func(ih->arg);
}

int iwm_pci_intr_map_msix(struct pci_attach_args *pa, int vec,
                          pci_intr_handle_t *ihp) {
  (void)pa;
  (void)vec;
  (void)ihp;
  /* Prefer MSI path through atto's existing pci_msi_enable. */
  return -1;
}

int iwm_pci_intr_map_msi(struct pci_attach_args *pa, pci_intr_handle_t *ihp) {
  struct iwm_intr_handle *ih;

  if (pa == NULL || pa->pa_atto_dev == NULL || ihp == NULL)
    return EINVAL;
  ih = (struct iwm_intr_handle *)kmalloc(sizeof(*ih));
  if (ih == NULL)
    return ENOMEM;
  memset(ih, 0, sizeof(*ih));
  ih->pdev = pa->pa_atto_dev;
  ih->vector = -1;
  *ihp = ih;
  return 0;
}

int iwm_pci_intr_map(struct pci_attach_args *pa, pci_intr_handle_t *ihp) {
  /* No INTx fallback in atto bring-up path; use MSI. */
  return iwm_pci_intr_map_msi(pa, ihp);
}

void *iwm_pci_intr_establish(void *pc, pci_intr_handle_t ih, int level,
                             int (*func)(void *), void *arg, const char *name) {
  struct iwm_intr_handle *h = (struct iwm_intr_handle *)ih;
  int vector;

  (void)pc;
  (void)level;
  (void)name;
  if (h == NULL || h->pdev == NULL || func == NULL)
    return NULL;
  h->func = func;
  h->arg = arg;
  vector = irq_alloc(iwm_intr_trampoline, h);
  if (vector < 0)
    return NULL;
  if (!pci_msi_enable(h->pdev, (uint8_t)vector)) {
    irq_free(vector);
    return NULL;
  }
  h->vector = vector;
  return h;
}

void iwm_pci_intr_disestablish(void *pc, void *ih) {
  struct iwm_intr_handle *h = (struct iwm_intr_handle *)ih;
  (void)pc;
  if (h == NULL)
    return;
  if (h->vector >= 0) {
    irq_free(h->vector);
    h->vector = -1;
  }
}

const char *iwm_pci_intr_string(void *pc, pci_intr_handle_t ih) {
  (void)pc;
  (void)ih;
  return "msi";
}

uint32_t iwm_pci_conf_read(void *pc, pcitag_t tag, int reg) {
  uint32_t bus = (uint32_t)((tag >> 8) & 0xffu);
  uint32_t slot = (uint32_t)((tag >> 3) & 0x1fu);
  uint32_t func = (uint32_t)(tag & 0x7u);
  (void)pc;
  return pci_config_read32((uint8_t)bus, (uint8_t)slot, (uint8_t)func,
                           (uint8_t)reg);
}

void iwm_pci_conf_write(void *pc, pcitag_t tag, int reg, uint32_t val) {
  uint32_t bus = (uint32_t)((tag >> 8) & 0xffu);
  uint32_t slot = (uint32_t)((tag >> 3) & 0x1fu);
  uint32_t func = (uint32_t)(tag & 0x7u);
  (void)pc;
  pci_config_write32((uint8_t)bus, (uint8_t)slot, (uint8_t)func, (uint8_t)reg,
                     val);
}

int iwm_bus_dmamap_load_mbuf(bus_dma_tag_t tag, bus_dmamap_t map,
                             struct mbuf *m, int flags) {
  (void)tag;
  (void)map;
  (void)m;
  (void)flags;
  /* Data path only; must not be used in HW-only bring-up. */
  return ENOTSUP;
}

void *systq = (void *)1;
const uint8_t etherbroadcastaddr[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
const uint8_t etheranyaddr[6] = {0, 0, 0, 0, 0, 0};

const char *const ieee80211_state_name[6] = {"init",  "scan", "auth",
                                             "assoc", "run",  "?"};
