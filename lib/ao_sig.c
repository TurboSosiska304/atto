/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/ao.h>
#include <atto/ao_keys.h>
#include <atto/crypto.h>
#include <atto/ed25519.h>
#include <atto/errno.h>
#include <atto/printk.h>
#include <atto/string.h>

int ao_sig_policy_from_name(const char *name, enum ao_sig_policy *out) {
  if (name == NULL || out == NULL) {
    return -EINVAL;
  }
  if (strcmp(name, "off") == 0) {
    *out = AO_SIG_OFF;
    return 0;
  }
  if (strcmp(name, "warn") == 0) {
    *out = AO_SIG_WARN;
    return 0;
  }
  if (strcmp(name, "enforce") == 0) {
    *out = AO_SIG_ENFORCE;
    return 0;
  }
  return -EINVAL;
}

const char *ao_sig_policy_name(enum ao_sig_policy policy) {
  switch (policy) {
  case AO_SIG_OFF:
    return "off";
  case AO_SIG_WARN:
    return "warn";
  case AO_SIG_ENFORCE:
    return "enforce";
  default:
    return "unknown";
  }
}

static int key_revoked(const uint8_t *key_id, size_t key_id_len) {
  size_t i;

  for (i = 0; i < ao_revoked_key_count; i++) {
    if (ao_revoked_key_id_lens[i] == key_id_len &&
        memcmp(ao_revoked_key_ids[i], key_id, key_id_len) == 0) {
      return 1;
    }
  }
  return 0;
}

static const struct ao_trusted_key *find_key(const uint8_t *key_id,
                                             size_t key_id_len) {
  size_t i;

  for (i = 0; i < ao_trusted_key_count; i++) {
    if (ao_trusted_keys[i].key_id_len == key_id_len &&
        memcmp(ao_trusted_keys[i].key_id, key_id, key_id_len) == 0) {
      return &ao_trusted_keys[i];
    }
  }
  return NULL;
}

int ao_sig_verify_elf(const void *elf, size_t elf_len, size_t sig_off,
                      size_t sig_size, const struct atto_modsig_header *sig_hdr,
                      const uint8_t *key_id, const uint8_t *sig,
                      const uint8_t *payload_hash, enum ao_sig_policy policy) {
  uint8_t digest[ATTO_SHA256_DIGEST_LEN];
  const struct ao_trusted_key *key;

  (void)sig_hdr;
  if (policy == AO_SIG_OFF) {
    return 0;
  }
  if (elf == NULL || key_id == NULL || sig == NULL || payload_hash == NULL) {
    return -EINVAL;
  }
  if (sig_off > elf_len || sig_size > elf_len - sig_off) {
    return -EINVAL;
  }

  ao_hash_elf_zeroed_sig(elf, elf_len, sig_off, sig_size, digest);
  if (memcmp(digest, payload_hash, ATTO_SHA256_DIGEST_LEN) != 0) {
    printk("ao: signature payload hash mismatch\n");
    return -EPERM;
  }

  if (key_revoked(key_id, 32)) {
    printk("ao: module signing key is revoked\n");
    return -EACCES;
  }

  key = find_key(key_id, 32);
  if (key == NULL) {
    if (policy == AO_SIG_WARN) {
      printk("ao: module signed by unknown key (warn)\n");
      return 0;
    }
    printk("ao: module signed by unknown key\n");
    return -EACCES;
  }

  if (atto_ed25519_verify(key->public_key, digest, sizeof(digest), sig) != 0) {
    printk("ao: invalid module signature\n");
    return -EPERM;
  }

  return 0;
}
