/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum wifi_sim_scenario {
  WIFI_SIM_SCENARIO_OPEN = 0,
  WIFI_SIM_SCENARIO_TWO_AP = 1,
  WIFI_SIM_SCENARIO_DISAPPEAR = 2,
};

struct wifi_sim_ap {
  char ssid[33];
  uint8_t bssid[6];
  uint8_t channel;
  int8_t rssi;
  bool has_rsn;
  bool present;
};

struct wifi_sim_snapshot {
  int scenario;
  bool initialized;
  bool link_up;
  bool associated;
  uint8_t connected_bssid[6];
  char connected_ssid[33];
  uint8_t scan_count;
};

bool wifi_sim_init(void);
void wifi_sim_set_scenario(int scenario);
int wifi_sim_get_scenario(void);
bool wifi_sim_scan(void);
bool wifi_sim_connect(const char *ssid);
bool wifi_sim_disconnect(void);
bool wifi_sim_is_connected(void);
int wifi_sim_scan_results(struct wifi_sim_ap *out, int max_out);
void wifi_sim_get_snapshot(struct wifi_sim_snapshot *out);
void wifi_sim_set_ap_present(const char *ssid, bool present);
void wifi_sim_simulate_ap_loss(const char *ssid);
void wifi_sim_tick(void);
int wifi_sim_run_selftest(void);

int wifi_sim_build_beacon(const struct wifi_sim_ap *ap, uint8_t *buf,
                          size_t cap, uint16_t seq_ctrl);
int wifi_sim_build_probe_resp(const struct wifi_sim_ap *ap, const uint8_t *dst,
                              const uint8_t *src, uint8_t *buf, size_t cap,
                              uint16_t seq_ctrl);
