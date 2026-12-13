/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * Compiled-in development trust store for .ao module signatures.
 *
 * This is a TEST/DEVELOPMENT key. Production builds should replace or extend
 * this table with deployment keys. The private key lives at
 * tools/keys/ao-test.key and is only for signing test modules.
 */
struct ao_trusted_key {
  const uint8_t *key_id;
  size_t key_id_len;
  const uint8_t *public_key; /* 32-byte Ed25519 public key */
};

static const uint8_t ao_test_key_id[] = {
    0xfcu, 0xf2u, 0xf1u, 0x57u, 0xa7u, 0x68u, 0x7fu, 0x9au, 0x1du, 0xf9u, 0xb9u,
    0x0eu, 0x15u, 0xf2u, 0xa3u, 0x56u, 0x49u, 0x99u, 0x27u, 0xd5u, 0xdfu, 0x98u,
    0xefu, 0x92u, 0x4bu, 0x51u, 0xa7u, 0x75u, 0x81u, 0xdbu, 0xc0u, 0x70u};

static const uint8_t ao_test_pubkey[] = {
    0x53u, 0x61u, 0x92u, 0xa1u, 0xb3u, 0x36u, 0x2bu, 0x96u, 0x9fu, 0x75u, 0x9au,
    0x7fu, 0xf4u, 0x7au, 0x1au, 0x59u, 0xeeu, 0x54u, 0xe0u, 0x11u, 0x90u, 0x59u,
    0xa9u, 0xa3u, 0x19u, 0xafu, 0x10u, 0xabu, 0x21u, 0x2au, 0x0cu, 0xb2u};

static const struct ao_trusted_key ao_trusted_keys[] = {
    {ao_test_key_id, sizeof(ao_test_key_id), ao_test_pubkey},
};

static const size_t ao_trusted_key_count =
    sizeof(ao_trusted_keys) / sizeof(ao_trusted_keys[0]);

/* Compiled-in revoked key IDs (SHA-256 fingerprints). Empty by default. */
static const uint8_t *const ao_revoked_key_ids[] = {NULL};
static const size_t ao_revoked_key_id_lens[] = {0};
static const size_t ao_revoked_key_count = 0;
