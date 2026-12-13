/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define ATTO_MODINFO_MAGIC 0x4f4d5441u /* 'ATMO' little-endian */
#define ATTO_MODINFO_VERSION 1u
#define ATTO_MODINFO_ABI_VERSION 1u

#define ATTO_MODSIG_MAGIC 0x534f4d41u /* 'AMOS' little-endian */
#define ATTO_MODSIG_VERSION 1u

#define ATTO_MODINFO_F_HAS_SIGNATURE 0x00000002u
#define ATTO_MODINFO_F_TAINTS_KERNEL 0x00000004u
#define ATTO_MODINFO_F_KNOWN_MASK 0x00000006u

#define ATTO_MODSIG_HASH_SHA256 1u
#define ATTO_MODSIG_SIG_ED25519 1u

#define AO_MAX_NAME_LEN 32u
#define AO_MAX_SYMBOL_LEN 128u
#define AO_MAX_DEPS 16u
#define AO_MAX_EXPORTS 256u

struct atto_modinfo_header {
  uint32_t magic;
  uint16_t header_version;
  uint16_t header_size;
  uint32_t abi_version;
  uint32_t module_version_major;
  uint32_t module_version_minor;
  uint32_t module_version_patch;
  uint32_t flags;
  uint32_t name_off;
  uint32_t version_off;
  uint32_t license_off;
  uint32_t author_off;
  uint32_t description_off;
  uint32_t build_id_off;
  uint32_t dep_count;
  uint32_t dep_off;
  uint32_t export_count;
  uint32_t export_off;
  uint32_t init_symbol_off;
  uint32_t exit_symbol_off;
  uint32_t strtab_off;
  uint32_t strtab_size;
  uint32_t section_size;
  uint32_t crc32;
};

struct atto_modinfo_dep {
  uint32_t name_off;
  uint32_t version_major;
  uint32_t version_minor;
  uint32_t version_patch;
  uint32_t flags;
};

struct atto_modinfo_export {
  uint32_t name_off;
  uint32_t abi_tag_off;
  uint32_t flags;
  uint32_t reserved;
};

struct atto_modsig_header {
  uint32_t magic;
  uint16_t header_version;
  uint16_t header_size;
  uint32_t hash_algo;
  uint32_t sig_algo;
  uint32_t key_id_len;
  uint32_t key_id_off;
  uint32_t sig_len;
  uint32_t sig_off;
  uint32_t payload_hash_len;
  uint32_t payload_hash_off;
  uint32_t section_size;
};

struct ao_modinfo_view {
  const struct atto_modinfo_header *hdr;
  const char *name;
  const char *version;
  const char *license;
  const char *author;
  const char *description;
  const char *build_id;
  const char *init_symbol;
  const char *exit_symbol;
  const struct atto_modinfo_dep *deps;
  const struct atto_modinfo_export *exports;
  const char *strtab;
  uint32_t strtab_size;
};

uint32_t ao_crc32(const void *data, size_t len);

/**
 * Parse and validate a .atto.modinfo section.
 *
 * The input buffer must contain the full section bytes.
 *
 * \returns 0 on success, negative atto errno-like code on failure.
 */
int ao_modinfo_parse(const void *buf, size_t len, struct ao_modinfo_view *out);

/**
 * Parse and validate a .atto.sig section.
 *
 * \returns 0 on success, negative code on failure.
 */
int ao_modsig_parse(const void *buf, size_t len,
                    const struct atto_modsig_header **out_hdr,
                    const uint8_t **key_id, const uint8_t **sig,
                    const uint8_t **payload_hash);

enum ao_sig_policy {
  AO_SIG_OFF = 0,
  AO_SIG_WARN = 1,
  AO_SIG_ENFORCE = 2,
};

int ao_sig_policy_from_name(const char *name, enum ao_sig_policy *out);
const char *ao_sig_policy_name(enum ao_sig_policy policy);

void ao_hash_elf_zeroed_sig(const void *elf, size_t elf_len, size_t sig_off,
                            size_t sig_size, uint8_t out[32]);

/*
 * Verify .ao signature over ELF bytes. The signature covers the whole ELF file
 * with the .atto.sig section bytes zeroed.
 */
int ao_sig_verify_elf(const void *elf, size_t elf_len, size_t sig_off,
                      size_t sig_size, const struct atto_modsig_header *sig_hdr,
                      const uint8_t *key_id, const uint8_t *sig,
                      const uint8_t *payload_hash, enum ao_sig_policy policy);

struct ao_module {
  char name[33];
  uint32_t version_major;
  uint32_t version_minor;
  uint32_t version_patch;
  void *load_base;
  size_t load_size;
  int (*init_fn)(void);
  void (*exit_fn)(void);
  uint32_t refcount;
  struct ao_module *next;
};

/** Snapshot of a loaded module for debugfs, decoupled from struct ao_module. */
struct ao_module_info {
  char name[33];
  uint32_t version_major;
  uint32_t version_minor;
  uint32_t version_patch;
  uint32_t refcount;
};

int ao_load_elf(const void *elf, size_t elf_len, enum ao_sig_policy policy,
                struct ao_module **out);
int ao_unload_module(const char *name);
struct ao_module *ao_find_module(const char *name);
void ao_list_modules(void);
/** Copy up to \p max loaded modules. \returns the count. */
size_t ao_collect_info(struct ao_module_info *out, size_t max);
void ao_init(void);
