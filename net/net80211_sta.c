/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/net80211_sta.h>
#include <atto/string.h>

void net80211_sta_ctx_init(struct net80211_sta_ctx *ctx,
                           const struct net80211_drv_ops *drv, void *drv_ctx) {
  if (ctx == NULL) {
    return;
  }
  memset(ctx, 0, sizeof(*ctx));
  net80211_sta_init(&ctx->sta);
  net80211_wpa_init(&ctx->wpa);
  wpa_supplicant_init(&ctx->supp);
  ctx->drv = drv;
  ctx->drv_ctx = drv_ctx;
}

int net80211_sta_connect(struct net80211_sta_ctx *ctx, const uint8_t local[6],
                         const char *passphrase, const uint8_t *ssid,
                         size_t ssid_len) {
  int rc;

  if (ctx == NULL || local == NULL || ssid == NULL) {
    return NET80211_ERR_INVAL;
  }
  ctx->open = (passphrase == NULL || passphrase[0] == '\0') ? 1 : 0;
  net80211_sta_set_local(&ctx->sta, local);
  net80211_sta_set_ssid(&ctx->sta, ssid, ssid_len);
  if (ctx->open == 0) {
    rc = wpa_derive_pmk(passphrase, ssid, ssid_len, ctx->supp.pmk);
    if (rc != 0) {
      return rc;
    }
  }
  memcpy(ctx->supp.spa, local, 6);
  rc = net80211_sta_scan_start(&ctx->sta, 5000);
  if (rc != NET80211_OK) {
    return rc;
  }
  ctx->started = 1;
  if (ctx->drv != NULL && ctx->drv->scan_start != NULL) {
    return ctx->drv->scan_start(ctx->drv_ctx);
  }
  return NET80211_OK;
}

static int net80211_sta_send_auth(struct net80211_sta_ctx *ctx) {
  uint8_t frame[64];
  int len;

  len = net80211_sta_build_auth(&ctx->sta, frame, sizeof(frame), 1);
  if (len < 0) {
    return len;
  }
  if (ctx->drv == NULL || ctx->drv->tx_mgmt == NULL) {
    return NET80211_ERR_INVAL;
  }
  return ctx->drv->tx_mgmt(ctx->drv_ctx, frame, (size_t)len);
}

static int net80211_sta_send_assoc(struct net80211_sta_ctx *ctx) {
  uint8_t frame[256];
  uint8_t rsn[32];
  int rsn_len = 0;
  int len;

  if (ctx->open == 0) {
    rsn_len = wpa_build_rsn_ie(rsn, sizeof(rsn));
    if (rsn_len < 0) {
      return rsn_len;
    }
  }
  len = net80211_sta_build_assoc(&ctx->sta, frame, sizeof(frame), 2,
                                 ctx->open == 0 ? rsn : NULL,
                                 ctx->open == 0 ? (size_t)rsn_len : 0U);
  if (len < 0) {
    return len;
  }
  if (ctx->drv == NULL || ctx->drv->tx_mgmt == NULL) {
    return NET80211_ERR_INVAL;
  }
  return ctx->drv->tx_mgmt(ctx->drv_ctx, frame, (size_t)len);
}

int net80211_sta_scan_select_best(struct net80211_sta_ctx *ctx) {
  uint8_t best = 0;
  int8_t best_rssi = -128;
  uint8_t count;
  uint8_t i;
  int found_match = 0;
  int rc;

  if (ctx == NULL) {
    return NET80211_ERR_INVAL;
  }
  if (net80211_sta_state(&ctx->sta) != NET80211_STA_FOUND) {
    return NET80211_ERR_STATE;
  }
  count = net80211_sta_scan_count(&ctx->sta);
  for (i = 0; i < count; i++) {
    struct net80211_scan_result r;

    if (net80211_sta_scan_result(&ctx->sta, i, &r) != NET80211_OK) {
      continue;
    }
    {
      int ssid_match = (ctx->sta.ssid_len == 0) ||
                       (r.ssid_len == ctx->sta.ssid_len &&
                        memcmp(r.ssid, ctx->sta.ssid, r.ssid_len) == 0);

      if (ssid_match == 0) {
        continue;
      }
      if (found_match == 0 || r.rssi > best_rssi) {
        best = i;
        best_rssi = r.rssi;
        found_match = 1;
      }
    }
  }
  if (found_match == 0) {
    return NET80211_ERR_STATE;
  }
  rc = net80211_sta_select(&ctx->sta, best);
  if (rc != NET80211_OK) {
    return rc;
  }
  memcpy(ctx->supp.aa, ctx->sta.bssid, 6);
  rc = net80211_sta_begin_auth(&ctx->sta, 1000);
  if (rc != NET80211_OK) {
    return rc;
  }
  return net80211_sta_send_auth(ctx);
}

int net80211_sta_on_mgmt(struct net80211_sta_ctx *ctx, const uint8_t *frame,
                         size_t len, int8_t rssi) {
  uint32_t state;
  int rc;

  if (ctx == NULL || frame == NULL) {
    return NET80211_ERR_INVAL;
  }

  state = net80211_sta_state(&ctx->sta);
  if (state == NET80211_STA_SCANNING || state == NET80211_STA_FOUND) {
    rc = net80211_sta_scan_feed_rssi(&ctx->sta, frame, len, rssi);
    return rc;
  }

  if (state == NET80211_STA_AUTHENTICATING) {
    rc = net80211_sta_feed_auth(&ctx->sta, frame, len);
    if (rc != NET80211_OK) {
      return rc;
    }
    if (net80211_sta_state(&ctx->sta) == NET80211_STA_AUTHENTICATED) {
      rc = net80211_sta_begin_assoc(&ctx->sta, 1000, 10);
      if (rc != NET80211_OK) {
        return rc;
      }
      return net80211_sta_send_assoc(ctx);
    }
    return NET80211_OK;
  }

  if (state == NET80211_STA_ASSOCIATING) {
    rc = net80211_sta_feed_assoc(&ctx->sta, frame, len);
    if (rc != NET80211_OK) {
      return rc;
    }
    if (net80211_sta_state(&ctx->sta) == NET80211_STA_ASSOCIATED) {
      if (ctx->open == 0) {
        net80211_wpa_start(&ctx->wpa);
      }
    }
    return NET80211_OK;
  }

  /* Deauth/disassoc handling. */
  net80211_sta_feed_deauth(&ctx->sta, frame, len);
  net80211_sta_feed_disassoc(&ctx->sta, frame, len);
  return NET80211_OK;
}

int net80211_sta_on_eapol(struct net80211_sta_ctx *ctx, const uint8_t *frame,
                          size_t len) {
  uint32_t wstate;
  uint8_t anonce[WPA_NONCE_LEN];
  int rc;

  if (ctx == NULL || frame == NULL) {
    return NET80211_ERR_INVAL;
  }
  if (net80211_sta_state(&ctx->sta) != NET80211_STA_ASSOCIATED) {
    return NET80211_ERR_STATE;
  }

  wstate = net80211_wpa_state(&ctx->wpa);
  if (wstate == NET80211_WPA_WAIT_MSG1) {
    rc = net80211_wpa_rx_msg1(&ctx->wpa, frame, len, anonce);
    if (rc != NET80211_OK) {
      return rc;
    }
    rc = wpa_supplicant_start_handshake(&ctx->supp, anonce);
    if (rc != 0) {
      return rc;
    }
    rc = net80211_wpa_set_snonce(&ctx->wpa, ctx->supp.snonce);
    if (rc != NET80211_OK) {
      return rc;
    }
    {
      uint8_t msg2[256];
      uint8_t rsn_ie[32];
      uint8_t tmp[256];
      uint8_t mic[WPA_MIC_LEN];
      int rsn_len;
      int msg2_len;

      rsn_len = wpa_build_rsn_ie(rsn_ie, sizeof(rsn_ie));
      if (rsn_len < 0) {
        return rsn_len;
      }
      memset(mic, 0, sizeof(mic));
      msg2_len =
          net80211_wpa_build_msg2(&ctx->wpa, tmp, sizeof(tmp), ctx->supp.snonce,
                                  mic, rsn_ie, (size_t)rsn_len);
      if (msg2_len < 0) {
        return msg2_len;
      }
      if (wpa_eapol_mic(ctx->supp.ptk.kck, tmp, (size_t)msg2_len, mic) != 0) {
        return -1;
      }
      msg2_len = net80211_wpa_build_msg2(&ctx->wpa, msg2, sizeof(msg2),
                                         ctx->supp.snonce, mic, rsn_ie,
                                         (size_t)rsn_len);
      if (msg2_len < 0) {
        return msg2_len;
      }
      if (ctx->drv == NULL || ctx->drv->tx_eapol == NULL) {
        return NET80211_ERR_INVAL;
      }
      return ctx->drv->tx_eapol(ctx->drv_ctx, ctx->sta.bssid, msg2,
                                (size_t)msg2_len);
    }
  }

  if (wstate == NET80211_WPA_WAIT_MSG3) {
    uint8_t scratch[512];
    uint8_t msg4[128];
    uint8_t mic[WPA_MIC_LEN];
    int msg4_len;

    rc = net80211_wpa_rx_msg3(&ctx->wpa, frame, len, wpa_verify_mic_cb,
                              wpa_install_keys_cb, &ctx->supp, scratch,
                              sizeof(scratch));
    if (rc != NET80211_OK) {
      /* MIC failure / replay -> deauth is policy; Rust marked FAILED. */
      return rc;
    }

    /* Build and send msg4. */
    memset(mic, 0, sizeof(mic));
    msg4_len = net80211_wpa_build_msg4(&ctx->wpa, msg4, sizeof(msg4), mic);
    if (msg4_len < 0) {
      return msg4_len;
    }
    /* Compute MIC over msg4 with MIC zeroed. */
    {
      uint8_t tmp[128];
      int tmp_len;

      tmp_len = net80211_wpa_build_msg4(&ctx->wpa, tmp, sizeof(tmp), mic);
      if (tmp_len < 0) {
        return tmp_len;
      }
      if (wpa_eapol_mic(ctx->supp.ptk.kck, tmp, (size_t)tmp_len, mic) != 0) {
        return -1;
      }
      msg4_len = net80211_wpa_build_msg4(&ctx->wpa, msg4, sizeof(msg4), mic);
      if (msg4_len < 0) {
        return msg4_len;
      }
    }

    if (ctx->drv != NULL && ctx->drv->install_key != NULL) {
      (void)ctx->drv->install_key(ctx->drv_ctx, 1, 0, ctx->supp.ptk.tk,
                                  WPA_TK_LEN, NULL, 0);
      if (ctx->supp.gtk_valid != 0) {
        (void)ctx->drv->install_key(ctx->drv_ctx, 0, ctx->supp.gtk_key_id,
                                    ctx->supp.gtk, ctx->supp.gtk_len, NULL, 0);
      }
    }

    if (ctx->drv == NULL || ctx->drv->tx_eapol == NULL) {
      return NET80211_ERR_INVAL;
    }
    return ctx->drv->tx_eapol(ctx->drv_ctx, ctx->sta.bssid, msg4,
                              (size_t)msg4_len);
  }

  return NET80211_OK;
}

int net80211_sta_ctx_tick(struct net80211_sta_ctx *ctx, uint32_t delta_ms) {
  if (ctx == NULL) {
    return NET80211_ERR_INVAL;
  }
  return net80211_sta_tick(&ctx->sta, delta_ms);
}

int net80211_sta_is_connected(const struct net80211_sta_ctx *ctx) {
  if (ctx == NULL) {
    return 0;
  }
  if (net80211_sta_state(&ctx->sta) != NET80211_STA_ASSOCIATED) {
    return 0;
  }
  if (ctx->open != 0) {
    return 1;
  }
  return net80211_wpa_state(&ctx->wpa) == NET80211_WPA_COMPLETE;
}
