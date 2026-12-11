/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi.h>
#include <atto/acpi_aml.h>
#include <atto/acpi_power.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ACPI_MAX_AML_TABLES 32

struct acpi_aml_table_info {
  char signature[5];
  uint64_t phys;
  const uint8_t *aml;
  uint32_t aml_len;
};

static struct acpi_aml_table_info g_aml_tables[ACPI_MAX_AML_TABLES];
static size_t g_aml_table_count;
static bool g_aml_walked;
static struct acpi_power_info g_power;

struct rsdp {
  char signature[8];
  uint8_t checksum;
  char oem_id[6];
  uint8_t revision;
  uint32_t rsdt_address;
  uint32_t length;
  uint64_t xsdt_address;
  uint8_t extended_checksum;
  uint8_t reserved[3];
} __attribute__((packed));

struct acpi_sdt_header {
  char signature[4];
  uint32_t length;
  uint8_t revision;
  uint8_t checksum;
  char oem_id[6];
  char oem_table_id[8];
  uint32_t oem_revision;
  uint32_t creator_id;
  uint32_t creator_revision;
} __attribute__((packed));

struct madt {
  struct acpi_sdt_header header;
  uint32_t lapic_address;
  uint32_t flags;
} __attribute__((packed));

struct madt_entry_header {
  uint8_t type;
  uint8_t length;
} __attribute__((packed));

struct madt_lapic {
  struct madt_entry_header header;
  uint8_t processor_id;
  uint8_t apic_id;
  uint32_t flags;
} __attribute__((packed));

struct madt_ioapic {
  struct madt_entry_header header;
  uint8_t ioapic_id;
  uint8_t reserved;
  uint32_t ioapic_address;
  uint32_t gsi_base;
} __attribute__((packed));

struct madt_iso {
  struct madt_entry_header header;
  uint8_t bus;
  uint8_t source;
  uint32_t gsi;
  uint16_t flags;
} __attribute__((packed));

struct madt_lapic64 {
  struct madt_entry_header header;
  uint16_t reserved;
  uint64_t lapic_address;
} __attribute__((packed));

static uint8_t checksum_sum(const void *data, size_t length) {
  const uint8_t *bytes = data;
  uint8_t sum = 0;
  size_t index;

  for (index = 0; index < length; index++)
    sum = (uint8_t)(sum + bytes[index]);

  return sum;
}

static bool validate_sdt(const struct acpi_sdt_header *header,
                         const char *signature) {
  if (header == NULL)
    return false;
  if (memcmp(header->signature, signature, 4) != 0)
    return false;
  if (header->length < sizeof(*header))
    return false;
  if (checksum_sum(header, header->length) != 0)
    return false;
  return true;
}

static bool acpi_map_range(uint64_t phys, size_t length) {
  uint64_t start;
  uint64_t end;

  if (length == 0 || length > (1U << 20))
    return false;

  start = phys & ~(ATTO_PAGE_SIZE - 1ULL);
  end = phys + (uint64_t)length - 1ULL;
  end &= ~(ATTO_PAGE_SIZE - 1ULL);
  for (; start <= end; start += ATTO_PAGE_SIZE) {
    uint8_t *virt = phys_to_virt(start);
    uint64_t virt_addr = (uint64_t)(uintptr_t)virt;

    if (paging_virt_to_phys(virt_addr) == 0) {
      if (!paging_map_page(virt_addr, start,
                           PAGING_WRITABLE | PAGING_NO_EXECUTE)) {
        printk("atto: acpi map failed phys=%p virt=%p\n",
               (void *)(uintptr_t)start, (void *)(uintptr_t)virt_addr);
        return false;
      }
    }
  }
  return true;
}

static void *phys_to_ptr(uint64_t phys, size_t length) {
  if (!acpi_map_range(phys, length))
    return NULL;
  return phys_to_virt(phys);
}

static const struct acpi_sdt_header *acpi_map_sdt(uint64_t phys) {
  const struct acpi_sdt_header *header;

  if (phys == 0)
    return NULL;
  if (!acpi_map_range(phys, sizeof(struct acpi_sdt_header))) {
    printk("atto: acpi map sdt header failed phys=%p\n",
           (void *)(uintptr_t)phys);
    return NULL;
  }
  header = (const struct acpi_sdt_header *)phys_to_virt(phys);
  if (header == NULL || header->length < sizeof(*header) ||
      header->length > (1U << 20))
    return NULL;
  if (!acpi_map_range(phys, header->length)) {
    printk("atto: acpi map sdt body failed phys=%p len=%u\n",
           (void *)(uintptr_t)phys, (unsigned int)header->length);
    return NULL;
  }
  return (const struct acpi_sdt_header *)phys_to_virt(phys);
}

static void acpi_log_table(const struct acpi_sdt_header *header,
                           uint64_t phys) {
  char sig[5];

  if (header == NULL)
    return;
  sig[0] = header->signature[0];
  sig[1] = header->signature[1];
  sig[2] = header->signature[2];
  sig[3] = header->signature[3];
  sig[4] = '\0';
#ifdef CONFIG_ATTO_ACPI_VERBOSE
  printk("atto: acpi table %s phys=%p len=%u rev=%u\n", sig,
         (void *)(uintptr_t)phys, (unsigned int)header->length,
         (unsigned int)header->revision);
#else
  (void)sig;
  (void)phys;
#endif
}

static void gas_copy(struct acpi_gas *out, const uint8_t *p) {
  if (out == NULL || p == NULL)
    return;
  out->address_space_id = p[0];
  out->bit_width = p[1];
  out->bit_offset = p[2];
  out->access_size = p[3];
  memcpy(&out->address, p + 4, sizeof(out->address));
}

static uint64_t fadt_field_u64(uint32_t lo, uint64_t x64, bool has_x64) {
  return acpi_power_pick_u64(lo, x64, has_x64);
}

static uint16_t read_u16(const uint8_t *p) {
  uint16_t v;

  memcpy(&v, p, sizeof(v));
  return v;
}

static uint32_t read_u32(const uint8_t *p) {
  uint32_t v;

  memcpy(&v, p, sizeof(v));
  return v;
}

static void acpi_parse_fadt(const struct acpi_sdt_header *header) {
  const uint8_t *p = (const uint8_t *)header;
  struct acpi_fadt_info *f = &g_power.fadt;

  if (header == NULL || header->length < 116U)
    return;
  memset(f, 0, sizeof(*f));
  f->valid = true;

  f->sci_int = read_u16(p + 46);
  f->smi_cmd_port = read_u32(p + 48);
  f->acpi_enable = p[52];
  f->acpi_disable = p[53];
  f->s4bios_req = p[54];
  f->pstate_cnt = p[55];
  f->pm1a_evt_blk = read_u32(p + 56);
  f->pm1b_evt_blk = read_u32(p + 60);
  f->pm1a_cnt_blk = read_u32(p + 64);
  f->pm1b_cnt_blk = read_u32(p + 68);
  f->pm2_cnt_blk = read_u32(p + 72);
  f->pm_tmr_blk = read_u32(p + 76);
  f->gpe0_blk = read_u32(p + 80);
  f->gpe1_blk = read_u32(p + 84);
  f->pm1_evt_len = p[88];
  f->pm1_cnt_len = p[89];
  f->pm2_cnt_len = p[90];
  f->pm_tmr_len = p[91];
  f->gpe0_blk_len = p[92];
  f->gpe1_blk_len = p[93];
  f->gpe1_base = p[94];
  f->cst_cnt = p[95];
  f->iapc_boot_arch = read_u16(p + 109);
  f->flags = read_u32(p + 112);

  if (header->length >= 129U) {
    gas_copy(&f->reset_reg, p + 116);
    f->reset_value = p[128];
    f->has_reset_reg =
        (f->reset_reg.address != 0 || f->reset_reg.bit_width != 0);
  }

  if (header->revision >= 2 && header->length >= 244U) {
    struct acpi_gas x;

    gas_copy(&x, p + 148);
    f->x_pm1a_evt_blk = x.address;
    f->has_x_pm1a_evt = (x.address != 0 || x.bit_width != 0);
    gas_copy(&x, p + 160);
    f->x_pm1b_evt_blk = x.address;
    f->has_x_pm1b_evt = (x.address != 0 || x.bit_width != 0);
    gas_copy(&x, p + 172);
    f->x_pm1a_cnt_blk = x.address;
    f->has_x_pm1a_cnt = (x.address != 0 || x.bit_width != 0);
    gas_copy(&x, p + 184);
    f->x_pm1b_cnt_blk = x.address;
    f->has_x_pm1b_cnt = (x.address != 0 || x.bit_width != 0);
    gas_copy(&x, p + 196);
    f->x_pm2_cnt_blk = x.address;
    f->has_x_pm2_cnt = (x.address != 0 || x.bit_width != 0);
    gas_copy(&x, p + 208);
    f->x_pm_tmr_blk = x.address;
    f->has_x_pm_tmr = (x.address != 0 || x.bit_width != 0);
    gas_copy(&x, p + 220);
    f->x_gpe0_blk = x.address;
    f->has_x_gpe0 = (x.address != 0 || x.bit_width != 0);
    gas_copy(&x, p + 232);
    f->x_gpe1_blk = x.address;
    f->has_x_gpe1 = (x.address != 0 || x.bit_width != 0);
  }

#ifdef CONFIG_ATTO_ACPI_VERBOSE
  printk("atto: acpi fadt sci_int=%u smi_cmd=0x%x acpi_en=0x%x/0x%x\n",
         (unsigned int)f->sci_int, (unsigned int)f->smi_cmd_port,
         (unsigned int)f->acpi_enable, (unsigned int)f->acpi_disable);
  printk("atto: acpi fadt pm1a evt=0x%lx(%u) cnt=0x%lx(%u)\n",
         (unsigned long)fadt_field_u64(f->pm1a_evt_blk, f->x_pm1a_evt_blk,
                                       f->has_x_pm1a_evt),
         (unsigned int)f->pm1_evt_len,
         (unsigned long)fadt_field_u64(f->pm1a_cnt_blk, f->x_pm1a_cnt_blk,
                                       f->has_x_pm1a_cnt),
         (unsigned int)f->pm1_cnt_len);
  printk("atto: acpi fadt pm1b evt=0x%lx cnt=0x%lx pm_tmr=0x%lx(%u)\n",
         (unsigned long)fadt_field_u64(f->pm1b_evt_blk, f->x_pm1b_evt_blk,
                                       f->has_x_pm1b_evt),
         (unsigned long)fadt_field_u64(f->pm1b_cnt_blk, f->x_pm1b_cnt_blk,
                                       f->has_x_pm1b_cnt),
         (unsigned long)fadt_field_u64(f->pm_tmr_blk, f->x_pm_tmr_blk,
                                       f->has_x_pm_tmr),
         (unsigned int)f->pm_tmr_len);
  printk(
      "atto: acpi fadt gpe0=0x%lx(%u,base=%u) gpe1=0x%lx(%u,base=%u)\n",
      (unsigned long)fadt_field_u64(f->gpe0_blk, f->x_gpe0_blk, f->has_x_gpe0),
      (unsigned int)f->gpe0_blk_len, 0U,
      (unsigned long)fadt_field_u64(f->gpe1_blk, f->x_gpe1_blk, f->has_x_gpe1),
      (unsigned int)f->gpe1_blk_len, (unsigned int)f->gpe1_base);
  printk("atto: acpi fadt flags=0x%x boot_arch=0x%x reset=%s\n",
         (unsigned int)f->flags, (unsigned int)f->iapc_boot_arch,
         f->has_reset_reg ? "yes" : "no");
  printk("atto: acpi fadt s3=unknown (\\_S3 SLP_TYP needs aml exec) "
         "s4bios=%u\n",
         (unsigned int)f->s4bios_req);
#endif
}

static void acpi_record_aml_table(const struct acpi_sdt_header *header,
                                  uint64_t phys) {
  struct acpi_aml_table_info *slot;
  size_t i;
  size_t b;
  size_t dump_len;

  if (header == NULL || header->length < sizeof(*header))
    return;
  if (g_aml_table_count >= ACPI_MAX_AML_TABLES) {
    printk("atto: acpi aml table limit reached\n");
    return;
  }
  for (i = 0; i < g_aml_table_count; i++) {
    if (g_aml_tables[i].phys == phys)
      return;
  }

  slot = &g_aml_tables[g_aml_table_count++];
  slot->signature[0] = header->signature[0];
  slot->signature[1] = header->signature[1];
  slot->signature[2] = header->signature[2];
  slot->signature[3] = header->signature[3];
  slot->signature[4] = '\0';
  slot->phys = phys;
  slot->aml = (const uint8_t *)(header + 1);
  slot->aml_len = header->length - (uint32_t)sizeof(*header);
#ifdef CONFIG_ATTO_ACPI_AML_WALK
  printk("atto: acpi aml %s len=%u rev=%u aml=%p\n", slot->signature,
         (unsigned int)slot->aml_len, (unsigned int)header->revision,
         (const void *)slot->aml);
  dump_len = slot->aml_len;
  if (dump_len > 16)
    dump_len = 16;
  printk("atto: acpi aml %s first=", slot->signature);
  for (b = 0; b < dump_len; b++) {
    printk("%x%s", (unsigned int)slot->aml[b], (b + 1 < dump_len) ? " " : "");
  }
  if (dump_len == 0)
    printk("(none)");
  printk("\n");
#else
  (void)b;
  (void)dump_len;
#endif
}

static bool acpi_sig_eq(const struct acpi_sdt_header *header, const char *sig) {
  if (header == NULL || sig == NULL)
    return false;
  return memcmp(header->signature, sig, 4) == 0;
}

static const char *power_kind_for(const struct acpi_aml_device_info *info) {
  const char *hid;
  const char *cid;

  if (info == NULL)
    return NULL;
  hid = info->hid[0] != '\0' ? info->hid : NULL;
  cid = info->cid[0] != '\0' ? info->cid : NULL;
  return acpi_power_classify(hid, cid);
}

static void acpi_power_record(const struct acpi_aml_device_info *info,
                              const char *kind) {
  struct acpi_power_device *d;
  uint8_t i;

  if (info == NULL || kind == NULL)
    return;
  if (g_power.device_count >= ACPI_POWER_MAX_DEVICES) {
    printk("atto: power dev table full path=%s\n", info->path);
    return;
  }
  d = &g_power.devices[g_power.device_count++];
  memset(d, 0, sizeof(*d));
  memcpy(d->path, info->path, sizeof(d->path));
  d->path[sizeof(d->path) - 1] = '\0';
  memcpy(d->hid, info->hid, sizeof(d->hid));
  d->hid[sizeof(d->hid) - 1] = '\0';
  memcpy(d->cid, info->cid, sizeof(d->cid));
  d->cid[sizeof(d->cid) - 1] = '\0';
  memcpy(d->uid, info->uid, sizeof(d->uid));
  d->uid[sizeof(d->uid) - 1] = '\0';
  d->adr = info->adr;
  d->sta = info->sta;
  d->has_adr = info->has_adr;
  d->has_sta = info->has_sta;
  d->hid_method = info->hid_method;
  d->cid_method = info->cid_method;
  d->uid_method = info->uid_method;
  d->adr_method = info->adr_method;
  d->sta_method = info->sta_method;
  d->crs_method = info->crs_method;
  d->crs_static = info->crs_static;
  d->crs_len = info->crs_len;
  for (i = 0; i < info->crs_len && i < sizeof(d->crs_data); i++)
    d->crs_data[i] = info->crs_data[i];
  d->crs = info->crs;
  d->kind = kind;

  if (acpi_power_hid_eq(kind, "ec"))
    g_power.ec_count++;
  else if (acpi_power_hid_eq(kind, "battery"))
    g_power.battery_count++;
  else if (acpi_power_hid_eq(kind, "ac-adapter"))
    g_power.ac_adapter_count++;
  else if (acpi_power_hid_eq(kind, "lid"))
    g_power.lid_count++;
  else if (acpi_power_hid_eq(kind, "thermal") || acpi_power_hid_eq(kind, "fan"))
    g_power.thermal_count++;
  else if (acpi_power_hid_eq(kind, "power-button"))
    g_power.power_button_count++;
  else if (acpi_power_hid_eq(kind, "sleep-button"))
    g_power.sleep_button_count++;
}

#define ACPI_MAX_I2C_CANDIDATES 8

struct acpi_i2c_candidate {
  char path[96];
  char hid[16];
  struct acpi_aml_crs crs;
  bool has_crs;
  bool method_backed;
};

static struct acpi_i2c_candidate g_i2c_candidates[ACPI_MAX_I2C_CANDIDATES];
static size_t g_i2c_candidate_count;
static struct acpi_i2c_hid_info g_i2c_touchpad;
static bool g_i2c_touchpad_resolved;

static bool acpi_name_eq(const char *a, const char *b) {
  size_t i = 0;

  if (a == NULL || b == NULL)
    return false;
  while (a[i] != '\0' && b[i] != '\0') {
    if (a[i] != b[i])
      return false;
    i++;
  }
  return a[i] == b[i];
}

static void acpi_copy_str(char *dst, size_t dst_len, const char *src) {
  size_t i = 0;

  if (dst == NULL || dst_len == 0)
    return;
  if (src == NULL) {
    dst[0] = '\0';
    return;
  }
  while (src[i] != '\0' && i + 1 < dst_len) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

static bool acpi_dev_has_hid(const struct acpi_aml_device_info *info,
                             const char *hid) {
  uint8_t i;

  if (info == NULL || hid == NULL)
    return false;
  if (acpi_name_eq(info->hid, hid))
    return true;
  if (acpi_name_eq(info->cid, hid))
    return true;
  for (i = 0; i < info->cid_count && i < ACPI_AML_MAX_CIDS; i++) {
    if (acpi_name_eq(info->cids[i], hid))
      return true;
  }
  return false;
}

static bool acpi_path_is_parent(const char *parent, const char *child) {
  size_t i = 0;
  size_t last_dot = 0;
  bool has_dot = false;

  if (parent == NULL || child == NULL)
    return false;
  while (child[i] != '\0') {
    if (child[i] == '.')
      last_dot = i, has_dot = true;
    i++;
  }
  if (!has_dot)
    return false;
  if (last_dot + 1 >= sizeof(((struct acpi_i2c_candidate *)0)->path))
    return false;
  /* parent path must match child prefix up to last dot */
  for (i = 0; i < last_dot; i++) {
    if (parent[i] == '\0' || parent[i] != child[i])
      return false;
  }
  return parent[last_dot] == '\0';
}

static void acpi_record_i2c_candidate(const struct acpi_aml_device_info *info) {
  struct acpi_i2c_candidate *c;
  bool interesting = false;

  if (info == NULL)
    return;
  interesting =
      acpi_dev_has_hid(info, "PNP0C50") || acpi_dev_has_hid(info, "INT344B") ||
      acpi_dev_has_hid(info, "INT3442") || acpi_dev_has_hid(info, "INT3443") ||
      acpi_dev_has_hid(info, "INT3444");
  if (!interesting)
    return;
  if (g_i2c_candidate_count >= ACPI_MAX_I2C_CANDIDATES) {
    printk("atto: acpi i2c candidate limit reached\n");
    return;
  }
  c = &g_i2c_candidates[g_i2c_candidate_count++];
  memset(c, 0, sizeof(*c));
  acpi_copy_str(c->path, sizeof(c->path), info->path);
  if (acpi_dev_has_hid(info, "PNP0C50"))
    acpi_copy_str(c->hid, sizeof(c->hid), "PNP0C50");
  else if (acpi_dev_has_hid(info, "INT344B"))
    acpi_copy_str(c->hid, sizeof(c->hid), "INT344B");
  else if (acpi_dev_has_hid(info, "INT3442"))
    acpi_copy_str(c->hid, sizeof(c->hid), "INT3442");
  else if (acpi_dev_has_hid(info, "INT3443"))
    acpi_copy_str(c->hid, sizeof(c->hid), "INT3443");
  else if (acpi_dev_has_hid(info, "INT3444"))
    acpi_copy_str(c->hid, sizeof(c->hid), "INT3444");
  else
    acpi_copy_str(c->hid, sizeof(c->hid),
                  info->hid[0] != '\0' ? info->hid : info->cid);
  c->crs = info->crs_res;
  c->has_crs = (info->crs != NULL && acpi_name_eq(info->crs, "static"));
  c->method_backed = (info->crs != NULL && acpi_name_eq(info->crs, "method"));
}

static void acpi_resolve_i2c_touchpad(void) {
  size_t i;
  struct acpi_i2c_candidate *touch = NULL;
  struct acpi_i2c_candidate *ctrl = NULL;

  if (g_i2c_touchpad_resolved)
    return;

  for (i = 0; i < g_i2c_candidate_count; i++) {
    struct acpi_i2c_candidate *c = &g_i2c_candidates[i];

    if (acpi_name_eq(c->hid, "PNP0C50")) {
      touch = c;
      break;
    }
  }

  if (touch == NULL) {
    printk("atto: acpi touchpad PNP0C50 not found\n");
    return;
  }

  if (touch->method_backed) {
    printk("atto: acpi touchpad %s _CRS is method-backed (not evaluated)\n",
           touch->path);
    g_i2c_touchpad.method_backed = true;
    acpi_copy_str(g_i2c_touchpad.acpi_path, sizeof(g_i2c_touchpad.acpi_path),
                  touch->path);
    acpi_copy_str(g_i2c_touchpad.hid, sizeof(g_i2c_touchpad.hid), touch->hid);
    g_i2c_touchpad_resolved = true;
    return;
  }

  if (!touch->has_crs || !touch->crs.has_i2c) {
    printk("atto: acpi touchpad %s missing static I2C _CRS (addr unknown)\n",
           touch->path);
    g_i2c_touchpad.method_backed = false;
    acpi_copy_str(g_i2c_touchpad.acpi_path, sizeof(g_i2c_touchpad.acpi_path),
                  touch->path);
    acpi_copy_str(g_i2c_touchpad.hid, sizeof(g_i2c_touchpad.hid), touch->hid);
    g_i2c_touchpad_resolved = true;
    return;
  }

  for (i = 0; i < g_i2c_candidate_count; i++) {
    struct acpi_i2c_candidate *c = &g_i2c_candidates[i];

    if (c == touch)
      continue;
    if (acpi_path_is_parent(c->path, touch->path)) {
      ctrl = c;
      break;
    }
  }

  if (ctrl == NULL) {
    printk("atto: acpi touchpad %s parent controller not found\n", touch->path);
    return;
  }

  acpi_copy_str(g_i2c_touchpad.controller_path,
                sizeof(g_i2c_touchpad.controller_path), ctrl->path);

  if (ctrl->method_backed) {
    printk(
        "atto: acpi i2c controller %s _CRS is method-backed (not evaluated)\n",
        ctrl->path);
    g_i2c_touchpad.method_backed = true;
    acpi_copy_str(g_i2c_touchpad.acpi_path, sizeof(g_i2c_touchpad.acpi_path),
                  touch->path);
    acpi_copy_str(g_i2c_touchpad.hid, sizeof(g_i2c_touchpad.hid), touch->hid);
    g_i2c_touchpad.i2c_address = touch->crs.i2c_address;
    g_i2c_touchpad.i2c_speed = touch->crs.i2c_speed;
    g_i2c_touchpad_resolved = true;
    return;
  }

  if (!ctrl->has_crs || !ctrl->crs.has_mem32) {
    printk("atto: acpi i2c controller %s missing static MMIO _CRS\n",
           ctrl->path);
    acpi_copy_str(g_i2c_touchpad.acpi_path, sizeof(g_i2c_touchpad.acpi_path),
                  touch->path);
    acpi_copy_str(g_i2c_touchpad.hid, sizeof(g_i2c_touchpad.hid), touch->hid);
    g_i2c_touchpad.i2c_address = touch->crs.i2c_address;
    g_i2c_touchpad.i2c_speed = touch->crs.i2c_speed;
    g_i2c_touchpad_resolved = true;
    return;
  }

  g_i2c_touchpad.found = true;
  g_i2c_touchpad.method_backed = false;
  acpi_copy_str(g_i2c_touchpad.acpi_path, sizeof(g_i2c_touchpad.acpi_path),
                touch->path);
  acpi_copy_str(g_i2c_touchpad.hid, sizeof(g_i2c_touchpad.hid), touch->hid);
  g_i2c_touchpad.i2c_address = touch->crs.i2c_address;
  g_i2c_touchpad.i2c_speed = touch->crs.i2c_speed;
  g_i2c_touchpad.hid_desc_reg = 0x0020U; /* common default */
  g_i2c_touchpad.controller_mmio = ctrl->crs.mem32_base;
  g_i2c_touchpad.controller_mmio_len = ctrl->crs.mem32_len;
  g_i2c_touchpad.controller_irq = ctrl->crs.irq;
  g_i2c_touchpad.controller_has_irq = ctrl->crs.has_irq;
  g_i2c_touchpad_resolved = true;

  printk("atto: acpi touchpad resolved path=%s addr=0x%x speed=%u\n",
         g_i2c_touchpad.acpi_path, (unsigned int)g_i2c_touchpad.i2c_address,
         (unsigned int)g_i2c_touchpad.i2c_speed);
  printk("atto: acpi touchpad controller=%s mmio=0x%lx len=0x%lx irq=%u\n",
         g_i2c_touchpad.controller_path,
         (unsigned long)g_i2c_touchpad.controller_mmio,
         (unsigned long)g_i2c_touchpad.controller_mmio_len,
         (unsigned int)g_i2c_touchpad.controller_irq);
}

static void acpi_print_aml_dev(void *ctx,
                               const struct acpi_aml_device_info *info) {
  const char *kind;

  (void)ctx;
  if (info == NULL)
    return;
  printk("atto: acpi dev path=%s HID=%s CID=%s", info->path,
         info->hid[0] != '\0' ? info->hid : "-",
         info->cid[0] != '\0' ? info->cid : "-");
  if (info->cid_count > 1) {
    uint8_t i;

    printk(" CIDS=");
    for (i = 0; i < info->cid_count && i < ACPI_AML_MAX_CIDS; i++) {
      printk("%s%s", info->cids[i],
             (i + 1U < info->cid_count && i + 1U < ACPI_AML_MAX_CIDS) ? ","
                                                                      : "");
    }
  }
  if (info->has_adr)
    printk(" ADR=0x%lx CRS=%s\n", (unsigned long)info->adr, info->crs);
  else
    printk(" ADR=- CRS=%s\n", info->crs);

  kind = power_kind_for(info);
  if (kind != NULL) {
    acpi_power_record(info, kind);
    printk("atto: power dev path=%s hid=%s kind=%s sta=%s crs=%s\n", info->path,
           info->hid[0] != '\0' ? info->hid : "-", kind,
           info->has_sta
               ? (info->sta != 0 ? "present-static" : "absent-static")
               : (info->sta_method ? "method-backed, not executed" : "unknown"),
           info->crs);
    if (info->hid_method || info->cid_method || info->uid_method ||
        info->adr_method || info->sta_method) {
      printk("atto: power dev path=%s fields method-backed, not executed\n",
             info->path);
    }
  }

  acpi_record_i2c_candidate(info);

  if (info->crs_res.has_mem32 || info->crs_res.has_irq ||
      info->crs_res.has_gpio_int || info->crs_res.has_gpio_io ||
      info->crs_res.has_i2c) {
    printk("atto: acpi crs path=%s mem32=%s", info->path,
           info->crs_res.has_mem32 ? "yes" : "no");
    if (info->crs_res.has_mem32)
      printk(" base=0x%lx len=0x%lx", (unsigned long)info->crs_res.mem32_base,
             (unsigned long)info->crs_res.mem32_len);
    printk(" irq=%s", info->crs_res.has_irq ? "yes" : "no");
    if (info->crs_res.has_irq)
      printk(" irq_num=%u", (unsigned int)info->crs_res.irq);
    printk(" gpio=%s", (info->crs_res.has_gpio_int || info->crs_res.has_gpio_io)
                           ? "yes"
                           : "no");
    if (info->crs_res.has_gpio_int)
      printk(" gpio_int=%u", (unsigned int)info->crs_res.gpio_int_pin);
    if (info->crs_res.has_gpio_io)
      printk(" gpio_io=%u", (unsigned int)info->crs_res.gpio_io_pin);
    if (info->crs_res.has_i2c)
      printk(" i2c=0x%x speed=%u", (unsigned int)info->crs_res.i2c_address,
             (unsigned int)info->crs_res.i2c_speed);
    else
      printk(" i2c=-");
    printk("\n");
  }
}

static void __attribute__((unused)) acpi_walk_aml_tables(void) {
  size_t i;

  if (g_aml_walked)
    return;
  g_aml_walked = true;
  memset(g_i2c_candidates, 0, sizeof(g_i2c_candidates));
  g_i2c_candidate_count = 0;
  memset(&g_i2c_touchpad, 0, sizeof(g_i2c_touchpad));
  g_i2c_touchpad_resolved = false;
  g_i2c_touchpad.hid_desc_reg = 0x0020U;

  for (i = 0; i < g_aml_table_count; i++) {
    struct acpi_aml_walk_stats stats;
    bool ok;
    size_t b;

    if (g_aml_tables[i].aml_len == 0) {
      printk("atto: acpi aml blob=%s empty\n", g_aml_tables[i].signature);
      continue;
    }

    ok = acpi_aml_walk(g_aml_tables[i].aml, g_aml_tables[i].aml_len,
                       acpi_print_aml_dev, NULL, &stats);
    printk("atto: acpi aml blob=%s objects=%u devices=%u scopes=%u methods=%u "
           "skipped=%u\n",
           g_aml_tables[i].signature, (unsigned int)stats.objects,
           (unsigned int)stats.devices, (unsigned int)stats.scopes,
           (unsigned int)stats.methods, (unsigned int)stats.skipped);
    if (!ok) {
      printk("atto: acpi aml blob=%s unknown-op off=0x%lx bytes=",
             g_aml_tables[i].signature, (unsigned long)stats.error_offset);
      for (b = 0; b < stats.error_bytes_len; b++)
        printk("%x%s", (unsigned int)stats.error_bytes[b],
               (b + 1 < stats.error_bytes_len) ? " " : "");
      printk("\n");
    }
  }

  acpi_resolve_i2c_touchpad();
}

static bool parse_madt(const struct madt *madt, struct acpi_info *out) {
  const uint8_t *ptr = (const uint8_t *)(madt + 1);
  const uint8_t *end = (const uint8_t *)madt + madt->header.length;

  out->lapic_address = madt->lapic_address;

  while (ptr + sizeof(struct madt_entry_header) <= end) {
    const struct madt_entry_header *entry =
        (const struct madt_entry_header *)ptr;

    if (entry->length < sizeof(*entry) || ptr + entry->length > end)
      return false;

    if (entry->type == 0 && entry->length >= sizeof(struct madt_lapic)) {
      const struct madt_lapic *lapic = (const struct madt_lapic *)ptr;

      if ((lapic->flags & 1U) != 0 && out->cpu_count < ACPI_MAX_CPUS) {
        struct acpi_cpu_info *cpu = &out->cpus[out->cpu_count++];

        cpu->apic_id = lapic->apic_id;
        cpu->processor_id = lapic->processor_id;
        cpu->enabled = true;
        cpu->bsp = false;
      }
    } else if (entry->type == 1 &&
               entry->length >= sizeof(struct madt_ioapic)) {
      const struct madt_ioapic *ioapic = (const struct madt_ioapic *)ptr;

      if (out->ioapic_count < ACPI_MAX_IOAPICS) {
        struct acpi_ioapic_info *io = &out->ioapics[out->ioapic_count++];

        io->id = ioapic->ioapic_id;
        io->address = ioapic->ioapic_address;
        io->gsi_base = ioapic->gsi_base;
      }
    } else if (entry->type == 2 && entry->length >= sizeof(struct madt_iso)) {
      const struct madt_iso *iso = (const struct madt_iso *)ptr;

      if (out->iso_count < ACPI_MAX_ISO) {
        struct acpi_iso_info *o = &out->isos[out->iso_count++];

        o->bus = iso->bus;
        o->source = iso->source;
        o->gsi = iso->gsi;
        o->flags = iso->flags;
      }
    } else if (entry->type == 5 &&
               entry->length >= sizeof(struct madt_lapic64)) {
      const struct madt_lapic64 *lapic64 = (const struct madt_lapic64 *)ptr;

      out->lapic_address = (uint32_t)lapic64->lapic_address;
    }

    ptr += entry->length;
  }

  return true;
}

bool acpi_parse(const struct boot_info *boot, struct acpi_info *out) {
  const struct rsdp *rsdp;
  const struct acpi_sdt_header *sdt;
  const struct madt *madt;
  size_t entries;
  size_t index;
  const uint8_t *table_bytes;

  if (out == NULL)
    return false;

  memset(out, 0, sizeof(*out));
  memset(g_aml_tables, 0, sizeof(g_aml_tables));
  g_aml_table_count = 0;
  g_aml_walked = false;
  memset(&g_power, 0, sizeof(g_power));

  if (boot == NULL || boot->rsdp_address == 0 || !boot->hhdm_available) {
    printk("atto: acpi rsdp unavailable\n");
    return false;
  }

  printk("atto: acpi rsdp=%p\n", (void *)(uintptr_t)boot->rsdp_address);
  if (boot->rsdp_address < 0x100000000ULL)
    rsdp = (const struct rsdp *)phys_to_ptr(boot->rsdp_address,
                                            sizeof(struct rsdp));
  else
    rsdp = (const struct rsdp *)(uintptr_t)boot->rsdp_address;
  if (rsdp == NULL) {
    printk("atto: acpi rsdp unavailable\n");
    return false;
  }
  if (memcmp(rsdp->signature, "RSD PTR ", 8) != 0) {
    printk("atto: acpi bad rsdp signature\n");
    return false;
  }

  if (checksum_sum(rsdp, 20) != 0) {
    printk("atto: acpi bad rsdp checksum\n");
    return false;
  }
  printk("atto: acpi rsdp ok rev=%u\n", (unsigned int)rsdp->revision);

  if (rsdp->revision >= 2 && rsdp->xsdt_address != 0) {
    if (rsdp->length < sizeof(*rsdp) || checksum_sum(rsdp, rsdp->length) != 0) {
      printk("atto: acpi bad rsdp extended checksum\n");
      return false;
    }
    sdt = acpi_map_sdt(rsdp->xsdt_address);
    if (!validate_sdt(sdt, "XSDT")) {
      printk("atto: acpi invalid xsdt\n");
      return false;
    }
    entries = (sdt->length - sizeof(*sdt)) / sizeof(uint64_t);
    table_bytes = (const uint8_t *)(sdt + 1);
  } else if (rsdp->rsdt_address != 0) {
    sdt = acpi_map_sdt(rsdp->rsdt_address);
    if (!validate_sdt(sdt, "RSDT")) {
      printk("atto: acpi invalid rsdt\n");
      return false;
    }
    entries = (sdt->length - sizeof(*sdt)) / sizeof(uint32_t);
    table_bytes = (const uint8_t *)(sdt + 1);
  } else {
    printk("atto: acpi no sdt\n");
    return false;
  }

  for (index = 0; index < entries; index++) {
    uint64_t phys_addr;
    const struct acpi_sdt_header *header;

    if (rsdp->revision >= 2 && rsdp->xsdt_address != 0) {
      uint64_t value;

      memcpy(&value, table_bytes + index * sizeof(uint64_t), sizeof(value));
      phys_addr = value;
    } else {
      uint32_t value32;

      memcpy(&value32, table_bytes + index * sizeof(uint32_t), sizeof(value32));
      phys_addr = value32;
    }

    header = acpi_map_sdt(phys_addr);
    if (header == NULL || header->length < sizeof(*header) ||
        checksum_sum(header, header->length) != 0) {
      printk("atto: acpi skip bad table phys=%p\n",
             (void *)(uintptr_t)phys_addr);
      continue;
    }

    acpi_log_table(header, phys_addr);

    if (acpi_sig_eq(header, "APIC")) {
      madt = (const struct madt *)header;
      if (!parse_madt(madt, out)) {
        printk("atto: acpi malformed madt\n");
        continue;
      }
      out->valid = out->cpu_count > 0;
      continue;
    }

    if (acpi_sig_eq(header, "FACP")) {
      uint64_t dsdt_addr = 0;
      const struct acpi_sdt_header *dsdt;

      acpi_parse_fadt(header);

      if (header->length >= 44U) {
        uint32_t dsdt32;

        memcpy(&dsdt32, (const uint8_t *)header + 40, sizeof(dsdt32));
        dsdt_addr = dsdt32;
      }
      if (header->length >= 148U) {
        uint64_t x_dsdt;

        memcpy(&x_dsdt, (const uint8_t *)header + 140, sizeof(x_dsdt));
        if (x_dsdt != 0)
          dsdt_addr = x_dsdt;
      }
      if (dsdt_addr == 0) {
        printk("atto: acpi fadt has no dsdt\n");
        continue;
      }
      dsdt = acpi_map_sdt(dsdt_addr);
      if (dsdt == NULL || !validate_sdt(dsdt, "DSDT")) {
        printk("atto: acpi invalid dsdt phys=%p\n",
               (void *)(uintptr_t)dsdt_addr);
        continue;
      }
      acpi_log_table(dsdt, dsdt_addr);
      acpi_record_aml_table(dsdt, dsdt_addr);
      continue;
    }

    if (acpi_sig_eq(header, "SSDT")) {
      acpi_record_aml_table(header, phys_addr);
      continue;
    }
  }

#ifdef CONFIG_ATTO_ACPI_AML_WALK
  acpi_walk_aml_tables();
#else
  printk("atto: acpi aml walk disabled at build time\n");
#endif
  g_power.valid = g_power.fadt.valid || g_power.device_count > 0;

  if (!out->valid)
    printk("atto: acpi madt not found\n");
  else
    printk("atto: acpi madt cpus=%u ioapics=%u\n", (unsigned int)out->cpu_count,
           (unsigned int)out->ioapic_count);
  return out->valid;
}

const struct acpi_power_info *acpi_power_get(void) {
  return &g_power;
}

void acpi_power_diag(void) {
  const struct acpi_fadt_info *f = &g_power.fadt;
  size_t i;

  if (!f->valid) {
    printk("atto: power fadt unavailable\n");
  } else {
    printk("atto: power fadt sci_int=%u smi=0x%x enable=0x%x disable=0x%x\n",
           (unsigned int)f->sci_int, (unsigned int)f->smi_cmd_port,
           (unsigned int)f->acpi_enable, (unsigned int)f->acpi_disable);
    printk("atto: power pm1a evt=0x%lx(%u) cnt=0x%lx(%u)\n",
           (unsigned long)fadt_field_u64(f->pm1a_evt_blk, f->x_pm1a_evt_blk,
                                         f->has_x_pm1a_evt),
           (unsigned int)f->pm1_evt_len,
           (unsigned long)fadt_field_u64(f->pm1a_cnt_blk, f->x_pm1a_cnt_blk,
                                         f->has_x_pm1a_cnt),
           (unsigned int)f->pm1_cnt_len);
    printk("atto: power pm1b evt=0x%lx cnt=0x%lx pm_tmr=0x%lx(%u)\n",
           (unsigned long)fadt_field_u64(f->pm1b_evt_blk, f->x_pm1b_evt_blk,
                                         f->has_x_pm1b_evt),
           (unsigned long)fadt_field_u64(f->pm1b_cnt_blk, f->x_pm1b_cnt_blk,
                                         f->has_x_pm1b_cnt),
           (unsigned long)fadt_field_u64(f->pm_tmr_blk, f->x_pm_tmr_blk,
                                         f->has_x_pm_tmr),
           (unsigned int)f->pm_tmr_len);
    printk("atto: power gpe0=0x%lx(%u) gpe1=0x%lx(%u,base=%u) flags=0x%x\n",
           (unsigned long)fadt_field_u64(f->gpe0_blk, f->x_gpe0_blk,
                                         f->has_x_gpe0),
           (unsigned int)f->gpe0_blk_len,
           (unsigned long)fadt_field_u64(f->gpe1_blk, f->x_gpe1_blk,
                                         f->has_x_gpe1),
           (unsigned int)f->gpe1_blk_len, (unsigned int)f->gpe1_base,
           (unsigned int)f->flags);
    printk("atto: power s3=unknown (\\_S3 SLP_TYP needs aml exec) s4bios=%u\n",
           (unsigned int)f->s4bios_req);
  }

  printk("atto: power devices=%u ec=%u battery=%u ac=%u lid=%u thermal=%u\n",
         (unsigned int)g_power.device_count, (unsigned int)g_power.ec_count,
         (unsigned int)g_power.battery_count,
         (unsigned int)g_power.ac_adapter_count,
         (unsigned int)g_power.lid_count, (unsigned int)g_power.thermal_count);
  printk("atto: power buttons power=%u sleep=%u\n",
         (unsigned int)g_power.power_button_count,
         (unsigned int)g_power.sleep_button_count);
  if (g_power.device_count == 0) {
    printk("atto: power no power-class devices found in static AML\n");
    printk("atto: power note: method-backed objects were not executed\n");
  }
  for (i = 0; i < g_power.device_count; i++) {
    const struct acpi_power_device *d = &g_power.devices[i];

    printk("atto: power dev[%u] kind=%s path=%s hid=%s sta=%s crs=%s\n",
           (unsigned int)i, d->kind, d->path, d->hid[0] != '\0' ? d->hid : "-",
           d->has_sta
               ? (d->sta != 0 ? "present-static" : "absent-static")
               : (d->sta_method ? "method-backed, not executed" : "unknown"),
           d->crs != NULL ? d->crs : "none");
  }
}

bool acpi_get_i2c_hid_touchpad(struct acpi_i2c_hid_info *out) {
  if (out == NULL)
    return false;
  *out = g_i2c_touchpad;
  return g_i2c_touchpad.found;
}
