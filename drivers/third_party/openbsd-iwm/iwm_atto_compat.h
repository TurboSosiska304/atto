/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

/*
 * atto compatibility surface for the vendored OpenBSD iwm driver.
 * This is atto-owned glue (MPL-2.0), not part of the vendored OpenBSD code.
 * It provides minimal types/macros for IWM_ATTO_HW_ONLY bring-up.
 */

#include <atto/cpu.h>
#include <atto/dma.h>
#include <atto/errno.h>
#include <atto/mmio.h>
#include <atto/pci.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/string.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef IWM_ATTO_HW_ONLY
#define IWM_ATTO_HW_ONLY 1
#endif

typedef uint8_t u_int8_t;
typedef uint16_t u_int16_t;
typedef uint32_t u_int32_t;
typedef uint64_t u_int64_t;
typedef unsigned int u_int;
typedef unsigned long u_long;
typedef unsigned char u_char;
typedef char *caddr_t;

struct timeval {
  long tv_sec;
  long tv_usec;
};
struct task {
  void (*t_func)(void *);
  void (*fn)(void *);
  void *t_arg;
  void *arg;
  int t_pending;
};

struct timeout {
  void (*to_func)(void *);
  void *to_arg;
  int to_time;
  int to_flags;
};
#ifndef _IWM_REFCNT_DEFINED
#define _IWM_REFCNT_DEFINED
struct refcnt {
  unsigned int refs;
};
#endif
struct device {
  char dv_xname[16];
  void *dv_parent;
};
typedef int32_t int32_t;
typedef uint64_t bus_addr_t;
typedef uint64_t bus_size_t;
typedef uintptr_t bus_space_handle_t;
typedef uintptr_t bus_space_tag_t;
typedef void *bus_dma_tag_t;
/* pci_intr_handle_t defined below */

struct bus_dma_segment {
  bus_addr_t ds_addr;
  bus_size_t ds_len;
};
typedef struct bus_dma_segment bus_dma_segment_t;

typedef struct bus_dmamap {
  bus_dma_segment_t *dm_segs;
  int dm_nsegs;
  size_t dm_mapsize;
  void *_dm_vaddr;
  bus_dma_segment_t _dm_seg_store;
} *bus_dmamap_t;

typedef int pcireg_t;
typedef uint32_t pcitag_t;
typedef void *pci_chipset_tag_t;

struct pci_attach_args {
  pci_chipset_tag_t pa_pc;
  bus_dma_tag_t pa_dmat;
  pcitag_t pa_tag;
  pcireg_t pa_id;
  pcireg_t pa_class;
  int pa_function;
  const struct pci_device *pa_atto_dev;
};

#define BUS_SPACE_MAP_LINEAR 0
#define BUS_DMA_NOWAIT 0
#define BUS_DMA_ALLOCNOW 0
#define BUS_DMA_COHERENT 0
#ifndef ENOTSUP
#define ENOTSUP 45
#endif
#ifndef ENXIO
#define ENXIO 6
#endif
#ifndef EFBIG
#define EFBIG 27
#endif
#ifndef EBUSY
#define EBUSY 16
#endif
#ifndef ENOBUFS
#define ENOBUFS 55
#endif
#ifndef M_WAIT
#define M_WAIT 1
#endif
#ifndef M_WAITOK
#define M_WAITOK 0
#define M_CANFAIL 0
#define M_DEVBUF 0
#define M_NOWAIT 0
#endif

#define BUS_DMA_COHERENT 0
#define BUS_DMA_READ 0
#define BUS_DMA_WRITE 0

#define IPL_NET 0
#define IPL_BIO 0

typedef struct {
  volatile int v;
} iwm_mutex_t;
#define mutex_init(m, ipl)                                                     \
  do {                                                                         \
    (m)->v = 0;                                                                \
    (void)(ipl);                                                               \
  } while (0)
#define mutex_enter(m)                                                         \
  do {                                                                         \
    (m)->v++;                                                                  \
  } while (0)
#define mutex_exit(m)                                                          \
  do {                                                                         \
    if ((m)->v > 0)                                                            \
      (m)->v--;                                                                \
  } while (0)

struct iwm_atto_softc {
  const struct pci_device *pdev;
  volatile uint8_t *regs;
  size_t regs_size;
};

static inline uint32_t iwm_atto_bus_read_4(bus_space_tag_t t,
                                           bus_space_handle_t h, bus_size_t o) {
  (void)t;
  return *(volatile uint32_t *)((volatile uint8_t *)h + o);
}
static inline void iwm_atto_bus_write_4(bus_space_tag_t t, bus_space_handle_t h,
                                        bus_size_t o, uint32_t v) {
  (void)t;
  *(volatile uint32_t *)((volatile uint8_t *)h + o) = v;
}
static inline uint8_t iwm_atto_bus_read_1(bus_space_tag_t t,
                                          bus_space_handle_t h, bus_size_t o) {
  (void)t;
  return *((volatile uint8_t *)h + o);
}
static inline void iwm_atto_bus_write_1(bus_space_tag_t t, bus_space_handle_t h,
                                        bus_size_t o, uint8_t v) {
  (void)t;
  *((volatile uint8_t *)h + o) = v;
}

#define bus_space_read_4 iwm_atto_bus_read_4
#define bus_space_write_4 iwm_atto_bus_write_4
#define bus_space_read_1 iwm_atto_bus_read_1
#define bus_space_write_1 iwm_atto_bus_write_1

#define BUS_SPACE_BARRIER_READ 0x01
#define BUS_SPACE_BARRIER_WRITE 0x02
#define BUS_SPACE_MAP_LINEAR 0
static inline int bus_space_map(bus_space_tag_t t, bus_addr_t addr,
                                bus_size_t size, int flags,
                                bus_space_handle_t *hp) {
  (void)t;
  (void)flags;
  (void)size;
  *hp = (bus_space_handle_t)addr;
  return 0;
}
static inline void bus_space_unmap(bus_space_tag_t t, bus_space_handle_t h,
                                   bus_size_t sz) {
  (void)t;
  (void)h;
  (void)sz;
}
static inline void bus_space_barrier(bus_space_tag_t t, bus_space_handle_t h,
                                     bus_size_t o, bus_size_t l, int f) {
  (void)t;
  (void)h;
  (void)o;
  (void)l;
  (void)f;
  __asm__ volatile("" ::: "memory");
}

void *iwm_atto_dma_alloc(size_t size, size_t align, bus_dmamap_t map);
void iwm_atto_dma_free(void *ptr, size_t size, bus_dmamap_t *map);
void iwm_atto_delay_us(uint32_t us);

struct iwm_intr_handle;
typedef struct iwm_intr_handle *pci_intr_handle_t;
struct iwm_intr_handle {
  int vector;
  int (*func)(void *);
  void *arg;
  const struct pci_device *pdev;
};
typedef struct iwm_intr_handle *iwm_intr_handle_t;

struct pci_matchid {
  int pm_vid;
  int pm_pid;
};

#define pci_conf_read(pc, tag, reg) iwm_pci_conf_read((pc), (tag), (reg))
#define pci_conf_write(pc, tag, reg, val)                                      \
  iwm_pci_conf_write((pc), (tag), (reg), (val))
uint32_t iwm_pci_conf_read(void *pc, pcitag_t tag, int reg);
void iwm_pci_conf_write(void *pc, pcitag_t tag, int reg, uint32_t val);

int iwm_pci_matchbyid(struct pci_attach_args *pa, const struct pci_matchid *ids,
                      int nent);
int iwm_pci_mapreg_map(struct pci_attach_args *pa, int reg, int type, int flags,
                       bus_space_tag_t *tagp, bus_space_handle_t *handlep,
                       bus_addr_t *basep, bus_size_t *sizep,
                       bus_size_t maxsize);
int iwm_pci_intr_map_msix(struct pci_attach_args *pa, int vec,
                          pci_intr_handle_t *ihp);
int iwm_pci_intr_map_msi(struct pci_attach_args *pa, pci_intr_handle_t *ihp);
int iwm_pci_intr_map(struct pci_attach_args *pa, pci_intr_handle_t *ihp);
void *iwm_pci_intr_establish(void *pc, pci_intr_handle_t ih, int level,
                             int (*func)(void *), void *arg, const char *name);
void iwm_pci_intr_disestablish(void *pc, void *ih);
const char *iwm_pci_intr_string(void *pc, pci_intr_handle_t ih);

#define pci_matchbyid iwm_pci_matchbyid
#define pci_mapreg_map iwm_pci_mapreg_map
#define pci_intr_map_msix iwm_pci_intr_map_msix
#define pci_intr_map_msi iwm_pci_intr_map_msi
#define pci_intr_map iwm_pci_intr_map
#define pci_intr_establish iwm_pci_intr_establish
#define pci_intr_disestablish iwm_pci_intr_disestablish
#define pci_intr_string iwm_pci_intr_string
typedef struct iwm_intr_handle *iwm_pci_intr_handle_t;

int snprintf(char *buf, size_t size, const char *fmt, ...);
int loadfirmware(const char *name, unsigned char **bufp, size_t *buflen);

int iwm_bus_dmamap_create(bus_dma_tag_t tag, bus_size_t size, int nsegments,
                          bus_size_t maxsegsz, bus_size_t boundary, int flags,
                          bus_dmamap_t *dmamp);
void iwm_bus_dmamap_destroy(bus_dma_tag_t tag, bus_dmamap_t map);
struct mbuf;
int iwm_bus_dmamap_load_mbuf(bus_dma_tag_t tag, bus_dmamap_t map,
                             struct mbuf *m, int flags);
int iwm_bus_dmamap_load(bus_dma_tag_t tag, bus_dmamap_t map, void *buf,
                        bus_size_t buflen, void *p, int flags);
void iwm_bus_dmamap_unload(bus_dma_tag_t tag, bus_dmamap_t map);
void iwm_bus_dmamap_sync(bus_dma_tag_t tag, bus_dmamap_t map, bus_addr_t offset,
                         bus_size_t len, int ops);
#define bus_dmamap_create iwm_bus_dmamap_create
#define bus_dmamap_destroy iwm_bus_dmamap_destroy
#define bus_dmamap_load iwm_bus_dmamap_load
#define bus_dmamap_load_mbuf iwm_bus_dmamap_load_mbuf
#define bus_dmamap_unload iwm_bus_dmamap_unload
#define bus_dmamap_sync iwm_bus_dmamap_sync

/* bus_dmamem_* stubs are hardware-critical: implemented in compat.c. */
int iwm_bus_dmamem_alloc(bus_dma_tag_t tag, bus_size_t size,
                         bus_size_t alignment, bus_size_t boundary,
                         bus_dma_segment_t *segs, int nsegs, int *rsegs,
                         int flags);
void iwm_bus_dmamem_free(bus_dma_tag_t tag, bus_dma_segment_t *segs, int nsegs);
int iwm_bus_dmamem_map(bus_dma_tag_t tag, bus_dma_segment_t *segs, int nsegs,
                       size_t size, caddr_t *kvap, int flags);
void iwm_bus_dmamem_unmap(bus_dma_tag_t tag, void *kva, size_t size);
#define bus_dmamem_alloc iwm_bus_dmamem_alloc
#define bus_dmamem_free iwm_bus_dmamem_free
#define bus_dmamem_map iwm_bus_dmamem_map
#define bus_dmamem_unmap iwm_bus_dmamem_unmap

#define BUS_DMASYNC_PREWRITE 1
#define BUS_DMASYNC_POSTREAD 2
#define BUS_DMASYNC_POSTWRITE 4
#define BUS_DMASYNC_PREREAD 8

#define DELAY(us) iwm_atto_delay_us((uint32_t)(us))
#define delay(us) iwm_atto_delay_us((uint32_t)(us))

#define printf printk
#define splnet() 0
#define splx(s)                                                                \
  do {                                                                         \
    (void)(s);                                                                 \
  } while (0)
#define splassert(x)                                                           \
  do {                                                                         \
  } while (0)
extern void *systq;
#define task_set(t, f, a)                                                      \
  do {                                                                         \
    (t)->t_func = (f);                                                         \
    (t)->fn = (f);                                                             \
    (t)->t_arg = (a);                                                          \
    (t)->arg = (a);                                                            \
  } while (0)
#define task_add(q, t)                                                         \
  do {                                                                         \
    (void)(q);                                                                 \
    if ((t)->t_func)                                                           \
      (t)->t_func((t)->t_arg);                                                 \
  } while (0)
#define task_del(q, t)                                                         \
  do {                                                                         \
    (void)(q);                                                                 \
    (void)(t);                                                                 \
  } while (0)
#define timeout_add_msec(t, ms)                                                \
  do {                                                                         \
    (void)(t);                                                                 \
    (void)(ms);                                                                \
  } while (0)
#define timeout_add_usec(t, us)                                                \
  do {                                                                         \
    (void)(t);                                                                 \
    (void)(us);                                                                \
  } while (0)
#define timeout_add_sec(t, s)                                                  \
  do {                                                                         \
    (void)(t);                                                                 \
    (void)(s);                                                                 \
  } while (0)
#define timeout_add(t, v)                                                      \
  do {                                                                         \
    (void)(t);                                                                 \
    (void)(v);                                                                 \
  } while (0)
#define timeout_pending(t) (0)
#define timeout_initialized(t) (1)
#define hz 100
#define ticks 0

static inline void timeout_del(struct timeout *t) {
  (void)t;
}
void panic(const char *fmt, ...) __attribute__((noreturn));
#define panic(...)                                                             \
  do {                                                                         \
    printk(__VA_ARGS__);                                                       \
    for (;;)                                                                   \
      __asm__ volatile("hlt");                                                 \
  } while (0)

#ifndef setbit
#define setbit(a, i) ((a)[(i) / NBBY] |= (1U << ((i) % NBBY)))
#define clrbit(a, i) ((a)[(i) / NBBY] &= ~(1U << ((i) % NBBY)))
#define isset(a, i) (((a)[(i) / NBBY] & (1U << ((i) % NBBY))) != 0)
#define isclr(a, i) (((a)[(i) / NBBY] & (1U << ((i) % NBBY))) == 0)
#endif

#ifndef NBBY
#define NBBY 8
#ifndef PAGE_SIZE
#define PAGE_SIZE 4096
#endif
#endif

#ifndef howmany
#define howmany(x, y) (((x) + ((y) - 1)) / (y))
#endif
#ifndef roundup
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#endif
#ifndef powerof2
#define powerof2(x) ((((x) - 1) & (x)) == 0)
#endif

#ifndef nitems
#define nitems(_a) (sizeof((_a)) / sizeof((_a)[0]))
#endif

#ifndef __packed
#define __packed __attribute__((__packed__))
#endif
#ifndef __aligned
#define __aligned(x) __attribute__((__aligned__(x)))
#endif

#define M_DEVBUF 0
#define M_NOWAIT 0
#define M_ZERO 0x0002

static inline void *iwm_malloc(size_t size, int type, int flags) {
  void *p = kmalloc(size);
  (void)type;
  if (p != NULL && (flags & M_ZERO) != 0)
    memset(p, 0, size);
  return p;
}
static inline void iwm_free(void *p, int type, size_t size) {
  (void)type;
  (void)size;
  kfree(p);
}
#define malloc(sz, t, f) iwm_malloc((sz), (t), (f))
#define free(p, t, sz) iwm_free((p), (t), (sz))

#define le16_to_cpu(x) (x)
#define le32_to_cpu(x) (x)
#define le64_to_cpu(x) (x)
#define htole16(x) (x)
#define htole32(x) (x)
#define htole64(x) (x)
#define letoh16(x) (x)
#define letoh32(x) (x)
#define letoh64(x) (x)
#define le16toh(x) (x)
#define le32toh(x) (x)
#define le64toh(x) (x)
#define htobe32(x) (x)
#define betoh32(x) (x)

#ifndef ETHER_ADDR_LEN
#define ETHER_ADDR_LEN 6
#endif
#ifndef IEEE80211_NWID_LEN
#define IEEE80211_NWID_LEN 32
#endif
#ifndef IEEE80211_ADDR_LEN
#define IEEE80211_ADDR_LEN 6
#endif

#define KASSERT(x)                                                             \
  do {                                                                         \
    if (!(x))                                                                  \
      panic("iwm: KASSERT");                                                   \
  } while (0)

#ifndef INFSLP
#define INFSLP UINT64_MAX
#endif
#ifndef PCATCH
#define PCATCH 1
#endif
#ifndef SEC_TO_NSEC
#define SEC_TO_NSEC(s) ((uint64_t)(s) * 1000000000ULL)
#endif
#ifndef MSEC_TO_NSEC
#define MSEC_TO_NSEC(ms) ((uint64_t)(ms) * 1000000ULL)
#endif
#ifndef USEC_TO_NSEC
#define USEC_TO_NSEC(us) ((uint64_t)(us) * 1000ULL)
#endif

int tsleep_nsec(const void *ident, int priority, const char *wmesg,
                uint64_t nsec);
void wakeup(const void *ident);

#ifndef IEEE80211_ADDR_COPY
#define IEEE80211_ADDR_COPY(dst, src) memcpy((dst), (src), 6)
#endif
#ifndef ETHER_IS_MULTICAST
#define ETHER_IS_MULTICAST(addr) (((addr)[0]) & 0x01)
#endif
#ifndef IEEE80211_IS_MULTICAST
#define IEEE80211_ADDR_EQ(a, b) (memcmp((a), (b), 6) == 0)
#define IEEE80211_IS_MULTICAST(_a) (((const uint8_t *)(_a))[0] & 0x01)
#endif
static inline int task_pending(struct task *t) {
  (void)t;
  return 0;
}
static inline void taskq_del_barrier(void *q, struct task *t) {
  (void)q;
  (void)t;
}

extern const uint8_t etherbroadcastaddr[6];
extern const uint8_t etheranyaddr[6];
