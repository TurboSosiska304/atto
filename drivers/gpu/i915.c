/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/i915.h>
#include <atto/pci.h>
#include <atto/printk.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Intel Gen9 (Skylake/Kaby Lake) display register offsets within the
 * MMIO BAR. Values are hardware interface facts taken from public Intel
 * documentation and the Linux i915 driver read as documentation only; no
 * GPL code is copied.
 */

#define I915_PCI_VENDOR_INTEL 0x8086
#define I915_PCI_CLASS_DISPLAY 0x03

#define I915_REG_HTOTAL_A 0x60000u
#define I915_REG_HBLANK_A 0x60004u
#define I915_REG_HSYNC_A 0x60008u
#define I915_REG_VTOTAL_A 0x6000cu
#define I915_REG_VBLANK_A 0x60010u
#define I915_REG_VSYNC_A 0x60014u
#define I915_REG_PIPEASRC 0x6001cu

#define I915_REG_PIPEACONF_A 0x70008u
#define I915_REG_TRANSACONF_A 0x70008u
#define I915_REG_PIPEASTAT_A 0x70024u

#define I915_REG_DSPACNTR 0x70180u
#define I915_REG_DSPALINOFF 0x70184u
#define I915_REG_DSPASTRIDE 0x70188u
#define I915_REG_DSPASURF 0x7019cu

#define I915_REG_DPLL_CTRL1 0x6c058u
#define I915_REG_DPLL_CTRL2 0x6c05cu
#define I915_REG_DPLL_STATUS 0x6c060u

#define I915_REG_CDCLK_CTL 0x46000u
#define I915_REG_DBUF_CTL 0x45008u

#define I915_REG_PORT_CLK_SEL_DDIA 0x46100u
#define I915_REG_PORT_CLK_SEL_DDIB 0x46104u

#define I915_REG_FUSE_STRAP 0x42014u
#define I915_REG_SFUSE_STRAP 0xc2014u

#define I915_REG_PWR_WELL_CTL1 0x45400u
#define I915_REG_PWR_WELL_CTL2 0x45404u

#define I915_REG_PCH_DPLL_A 0xc6014u
#define I915_REG_PCH_DPLL_B 0xc6018u

#define I915_REG_DDI_BUF_CTL_A 0x64000u
#define I915_REG_DDI_BUF_CTL_B 0x64100u

#define I915_TRANS_CONF_ENABLE (1u << 31)
#define I915_TRANS_CONF_STATE (1u << 30)

#define I915_PLANE_CTL_ENABLE (1u << 31)

#define I915_DBUF_POWER_REQUEST (1u << 31)
#define I915_DBUF_POWER_STATE (1u << 30)

static const uint16_t i915_gen9_ids[] = {
    0x1906, /* SKL ULT GT1 */
    0x1916, /* SKL ULT GT2 */
    0x1926, /* SKL ULT GT3 */
    0x191e, /* SKL ULX GT2 */
    0x1902, /* SKL DT GT1 */
    0x1912, /* SKL DT GT2 */
    0x191b, /* SKL Halo GT2 */
    0x5916, /* KBL ULT GT2 */
    0x591e, /* KBL ULX GT2 */
    0x5926, /* KBL ULT GT3 */
    0x5912, /* KBL DT GT2 */
    0x5917, /* KBL Mobile GT2 */
    0x5906, /* KBL ULT GT1 */
    0x5902, /* KBL DT GT1 */
    0x5927, /* KBL ULT GT3 */
    0x3ea5, /* CFL ULT GT3 */
};

static volatile uint8_t *i915_mmio;
static size_t i915_mmio_size;
static bool i915_found;

static inline uint32_t i915_read32(uint32_t offset) {
  if (i915_mmio == NULL)
    return 0;
  if (i915_mmio_size != 0 && (size_t)offset + sizeof(uint32_t) > i915_mmio_size)
    return 0;
  return *(volatile const uint32_t *)(i915_mmio + offset);
}

static bool i915_is_supported(uint16_t device_id) {
  size_t i;

  for (i = 0; i < sizeof(i915_gen9_ids) / sizeof(i915_gen9_ids[0]); i++) {
    if (i915_gen9_ids[i] == device_id)
      return true;
  }

  return false;
}

static const struct pci_device *i915_find_device(void) {
  uint32_t count = pci_device_count();
  uint32_t i;

  for (i = 0; i < count; i++) {
    const struct pci_device *dev = pci_get_device(i);

    if (dev == NULL)
      continue;
    if (dev->vendor_id != I915_PCI_VENDOR_INTEL)
      continue;
    if (dev->class_code != I915_PCI_CLASS_DISPLAY)
      continue;
    if (i915_is_supported(dev->device_id))
      return dev;
  }

  return NULL;
}

static volatile uint8_t *i915_map_mmio(const struct pci_device *dev,
                                       size_t *size_out) {
  static const uint8_t bars[] = {0, 2, 1, 3, 4, 5};
  size_t i;

  /*
   * Prefer a memory BAR that looks like the register MMIO window (2MB or
   * 4MB). Fall back to the first mappable memory BAR.
   */
  for (i = 0; i < sizeof(bars); i++) {
    uint8_t bar = bars[i];
    size_t size = 0;
    void *p;

    if (bar >= 6)
      continue;
    if (dev->bar[bar] == 0 || dev->bar_size[bar] == 0)
      continue;
    if ((dev->bar[bar] & 0x1u) != 0)
      continue;
    if (dev->bar_size[bar] != 0x200000u && dev->bar_size[bar] != 0x400000u)
      continue;

    p = pci_map_bar(dev, bar, &size);
    if (p != NULL) {
      printk("i915: using BAR%u as MMIO (size 0x%lx)\n", (unsigned)bar,
             (unsigned long)size);
      if (size_out != NULL)
        *size_out = size;
      return (volatile uint8_t *)p;
    }
  }

  for (i = 0; i < sizeof(bars); i++) {
    uint8_t bar = bars[i];
    size_t size = 0;
    void *p;

    if (bar >= 6)
      continue;
    if (dev->bar[bar] == 0 || dev->bar_size[bar] == 0)
      continue;
    if ((dev->bar[bar] & 0x1u) != 0)
      continue;

    p = pci_map_bar(dev, bar, &size);
    if (p != NULL) {
      printk("i915: using BAR%u as MMIO fallback (size 0x%lx)\n", (unsigned)bar,
             (unsigned long)size);
      if (size_out != NULL)
        *size_out = size;
      return (volatile uint8_t *)p;
    }
  }

  return NULL;
}

static void i915_log_bars(const struct pci_device *dev) {
  uint8_t i;

  for (i = 0; i < 6; i++) {
    if (dev->bar[i] == 0 && dev->bar_size[i] == 0)
      continue;
    printk("i915: BAR%u addr=0x%lx size=0x%lx%s\n", (unsigned)i,
           (unsigned long)dev->bar[i], (unsigned long)dev->bar_size[i],
           (dev->bar[i] & 0x1u) != 0 ? " io" : " mem");
  }
}

static const char *i915_cdclk_mhz(uint32_t cdclk_ctl) {
  uint32_t val = (cdclk_ctl >> 26) & 0x3u;

  switch (val) {
  case 0:
    return "337.5MHz/0";
  case 1:
    return "450MHz";
  case 2:
    return "540MHz";
  case 3:
    return "675MHz";
  default:
    return "unknown";
  }
}

static void i915_dump_pipe(void) {
  uint32_t htotal = i915_read32(I915_REG_HTOTAL_A);
  uint32_t vtotal = i915_read32(I915_REG_VTOTAL_A);
  uint32_t pipeasrc = i915_read32(I915_REG_PIPEASRC);
  uint32_t transaconf = i915_read32(I915_REG_TRANSACONF_A);
  uint32_t pipeastat = i915_read32(I915_REG_PIPEASTAT_A);
  uint32_t dspacntr = i915_read32(I915_REG_DSPACNTR);
  uint32_t dspastride = i915_read32(I915_REG_DSPASTRIDE);
  uint32_t dspasurf = i915_read32(I915_REG_DSPASURF);
  uint32_t dspalinoff = i915_read32(I915_REG_DSPALINOFF);
  uint32_t h_active = (htotal & 0xffffu) + 1u;
  uint32_t h_total = ((htotal >> 16) & 0xffffu) + 1u;
  uint32_t v_active = (vtotal & 0xffffu) + 1u;
  uint32_t v_total = ((vtotal >> 16) & 0xffffu) + 1u;
  uint32_t src_w = (pipeasrc & 0xffffu) + 1u;
  uint32_t src_h = ((pipeasrc >> 16) & 0xffffu) + 1u;

  printk("i915: PIPEACONF/TRANSACONF_A=0x%lx enable=%u state=%u\n",
         (unsigned long)transaconf,
         (unsigned)((transaconf & I915_TRANS_CONF_ENABLE) != 0),
         (unsigned)((transaconf & I915_TRANS_CONF_STATE) != 0));
  printk("i915: PIPEASRC=0x%lx %ux%u\n", (unsigned long)pipeasrc,
         (unsigned)src_w, (unsigned)src_h);
  printk("i915: HTOTAL_A=0x%lx active=%u total=%u\n", (unsigned long)htotal,
         (unsigned)h_active, (unsigned)h_total);
  printk("i915: VTOTAL_A=0x%lx active=%u total=%u\n", (unsigned long)vtotal,
         (unsigned)v_active, (unsigned)v_total);
  printk("i915: PIPEASTAT_A=0x%lx\n", (unsigned long)pipeastat);
  printk("i915: DSPACNTR=0x%lx enable=%u\n", (unsigned long)dspacntr,
         (unsigned)((dspacntr & I915_PLANE_CTL_ENABLE) != 0));
  printk("i915: DSPASTRIDE=0x%lx DSPASURF=0x%lx DSPALINOFF=0x%lx\n",
         (unsigned long)dspastride, (unsigned long)dspasurf,
         (unsigned long)dspalinoff);
}

static void i915_dump_clocks(void) {
  uint32_t dpll_ctrl1 = i915_read32(I915_REG_DPLL_CTRL1);
  uint32_t dpll_ctrl2 = i915_read32(I915_REG_DPLL_CTRL2);
  uint32_t dpll_status = i915_read32(I915_REG_DPLL_STATUS);
  uint32_t cdclk_ctl = i915_read32(I915_REG_CDCLK_CTL);
  uint32_t port_a = i915_read32(I915_REG_PORT_CLK_SEL_DDIA);
  uint32_t port_b = i915_read32(I915_REG_PORT_CLK_SEL_DDIB);
  uint32_t pch_dpll_a = i915_read32(I915_REG_PCH_DPLL_A);
  uint32_t pch_dpll_b = i915_read32(I915_REG_PCH_DPLL_B);

  printk("i915: DPLL_CTRL1=0x%lx DPLL_CTRL2=0x%lx DPLL_STATUS=0x%lx\n",
         (unsigned long)dpll_ctrl1, (unsigned long)dpll_ctrl2,
         (unsigned long)dpll_status);
  printk("i915: CDCLK_CTL=0x%lx cdclk=%s\n", (unsigned long)cdclk_ctl,
         i915_cdclk_mhz(cdclk_ctl));
  printk("i915: PORT_CLK_SEL DDIA=0x%lx DDIB=0x%lx\n", (unsigned long)port_a,
         (unsigned long)port_b);
  printk("i915: PCH_DPLL_A=0x%lx PCH_DPLL_B=0x%lx\n", (unsigned long)pch_dpll_a,
         (unsigned long)pch_dpll_b);
}

static void i915_dump_power_and_fuse(void) {
  uint32_t dbuf_ctl = i915_read32(I915_REG_DBUF_CTL);
  uint32_t pwr1 = i915_read32(I915_REG_PWR_WELL_CTL1);
  uint32_t pwr2 = i915_read32(I915_REG_PWR_WELL_CTL2);
  uint32_t fuse = i915_read32(I915_REG_FUSE_STRAP);
  uint32_t sfuse = i915_read32(I915_REG_SFUSE_STRAP);
  uint32_t ddi_a = i915_read32(I915_REG_DDI_BUF_CTL_A);
  uint32_t ddi_b = i915_read32(I915_REG_DDI_BUF_CTL_B);

  printk("i915: DBUF_CTL=0x%lx power_req=%u power_state=%u\n",
         (unsigned long)dbuf_ctl,
         (unsigned)((dbuf_ctl & I915_DBUF_POWER_REQUEST) != 0),
         (unsigned)((dbuf_ctl & I915_DBUF_POWER_STATE) != 0));
  printk("i915: PWR_WELL_CTL1=0x%lx PWR_WELL_CTL2=0x%lx (read-only)\n",
         (unsigned long)pwr1, (unsigned long)pwr2);
  printk("i915: FUSE_STRAP=0x%lx SFUSE_STRAP=0x%lx\n", (unsigned long)fuse,
         (unsigned long)sfuse);
  printk(
      "i915: DDI_BUF_CTL_A=0x%lx enabled=%u DDI_BUF_CTL_B=0x%lx enabled=%u\n",
      (unsigned long)ddi_a, (unsigned)((ddi_a & (1u << 31)) != 0),
      (unsigned long)ddi_b, (unsigned)((ddi_b & (1u << 31)) != 0));
}

static void i915_dump_summary(void) {
  uint32_t transaconf = i915_read32(I915_REG_TRANSACONF_A);
  uint32_t pipeasrc = i915_read32(I915_REG_PIPEASRC);
  uint32_t dspastride = i915_read32(I915_REG_DSPASTRIDE);
  uint32_t dspasurf = i915_read32(I915_REG_DSPASURF);
  uint32_t cdclk_ctl = i915_read32(I915_REG_CDCLK_CTL);
  uint32_t port_a = i915_read32(I915_REG_PORT_CLK_SEL_DDIA);
  uint32_t port_b = i915_read32(I915_REG_PORT_CLK_SEL_DDIB);
  uint32_t src_w = (pipeasrc & 0xffffu) + 1u;
  uint32_t src_h = ((pipeasrc >> 16) & 0xffffu) + 1u;

  printk("i915: summary pipe_a=%s src=%ux%u surf=0x%lx stride=%u cdclk=%s "
         "ddi_a_sel=0x%lx ddi_b_sel=0x%lx\n",
         (transaconf & I915_TRANS_CONF_ENABLE) != 0 ? "enabled" : "disabled",
         (unsigned)src_w, (unsigned)src_h, (unsigned long)dspasurf,
         (unsigned)dspastride, i915_cdclk_mhz(cdclk_ctl),
         (unsigned long)(port_a & 0xfu), (unsigned long)(port_b & 0xfu));
}

void i915_diag(void) {
  if (!i915_found || i915_mmio == NULL) {
    printk("i915: diag: not found\n");
    return;
  }

  printk("i915: diag begin (read-only, no modeset)\n");
  i915_dump_pipe();
  i915_dump_clocks();
  i915_dump_power_and_fuse();
  i915_dump_summary();
  printk("i915: diag end\n");
}

bool i915_init(void) {
  const struct pci_device *dev;
  size_t size = 0;

  i915_found = false;
  i915_mmio = NULL;
  i915_mmio_size = 0;

  dev = i915_find_device();
  if (dev == NULL) {
    printk("i915: not found (no supported Intel Gen9 display device)\n");
    return false;
  }
  printk("i915: found Intel display device %x:%x rev=%u at %u:%u.%u\n",
         (unsigned)dev->vendor_id, (unsigned)dev->device_id,
         (unsigned)dev->revision, (unsigned)dev->bus, (unsigned)dev->slot,
         (unsigned)dev->function);
  i915_log_bars(dev);

  if (!pci_enable_memory(dev)) {
    printk("i915: failed to enable PCI memory access\n");
    return false;
  }
  (void)pci_enable_bus_master(dev);

  i915_mmio = i915_map_mmio(dev, &size);
  i915_mmio_size = size;
  if (i915_mmio == NULL) {
    printk("i915: failed to map MMIO BAR\n");
    return false;
  }

  i915_found = true;
  printk("i915: MMIO mapped at %p size=0x%lx\n", (void *)i915_mmio,
         (unsigned long)i915_mmio_size);
  i915_diag();
  return true;
}
