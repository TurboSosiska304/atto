/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define ATTO_ED25519_PUBLIC_KEY_LEN 32U
#define ATTO_ED25519_SIGNATURE_LEN 64U

/**
 * Verify an Ed25519 signature (RFC 8032).
 *
 * \param public_key 32-byte Ed25519 public key.
 * \param message message bytes.
 * \param message_len message length.
 * \param signature 64-byte signature (R || S).
 *
 * \returns 0 when the signature is valid, -1 otherwise.
 */
int atto_ed25519_verify(const uint8_t public_key[ATTO_ED25519_PUBLIC_KEY_LEN],
                        const void *message, size_t message_len,
                        const uint8_t signature[ATTO_ED25519_SIGNATURE_LEN]);
