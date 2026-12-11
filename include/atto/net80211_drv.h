/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

struct net80211_drv_ops {
  int (*tx_mgmt)(void *ctx, const uint8_t *frame, size_t len);
  int (*tx_eapol)(void *ctx, const uint8_t *dst, const uint8_t *frame,
                  size_t len);
  int (*tx_data)(void *ctx, const uint8_t *frame, size_t len);
  int (*install_key)(void *ctx, int pairwise, uint8_t key_id,
                     const uint8_t *key, size_t key_len, const uint8_t *pn,
                     size_t pn_len);
  int (*scan_start)(void *ctx);
};
