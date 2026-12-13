/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/net80211_drv.h>
#include <atto/net80211_rust.h>
#include <atto/wpa_supplicant.h>

#include <stddef.h>
#include <stdint.h>

struct net80211_sta_ctx {
  struct net80211_sta sta;
  struct net80211_wpa_state wpa;
  struct wpa_supplicant supp;
  const struct net80211_drv_ops *drv;
  void *drv_ctx;
  uint8_t started;
  uint8_t have_scan_req;
  uint8_t open;
  uint8_t _pad;
};

void net80211_sta_ctx_init(struct net80211_sta_ctx *ctx,
                           const struct net80211_drv_ops *drv, void *drv_ctx);
int net80211_sta_connect(struct net80211_sta_ctx *ctx, const uint8_t local[6],
                         const char *passphrase, const uint8_t *ssid,
                         size_t ssid_len);
int net80211_sta_on_mgmt(struct net80211_sta_ctx *ctx, const uint8_t *frame,
                         size_t len, int8_t rssi);
int net80211_sta_on_eapol(struct net80211_sta_ctx *ctx, const uint8_t *frame,
                          size_t len);
int net80211_sta_ctx_tick(struct net80211_sta_ctx *ctx, uint32_t delta_ms);
int net80211_sta_is_connected(const struct net80211_sta_ctx *ctx);
int net80211_sta_scan_select_best(struct net80211_sta_ctx *ctx);
