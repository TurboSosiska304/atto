/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/wifi_sim.h>

#include "test.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static void set_mac(uint8_t mac[6], uint8_t a, uint8_t b, uint8_t c, uint8_t d,
                    uint8_t e, uint8_t f) {
  mac[0] = a;
  mac[1] = b;
  mac[2] = c;
  mac[3] = d;
  mac[4] = e;
  mac[5] = f;
}

static uint16_t rd_le16(const uint8_t *p) {
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void test_wifi_sim_beacon_builder(void) {
  struct wifi_sim_ap ap;
  uint8_t frame[256];
  int len;
  size_t pos;
  int found_ssid = 0;
  int found_ds = 0;

  memset(&ap, 0, sizeof(ap));
  memcpy(ap.ssid, "atto-open", 10);
  set_mac(ap.bssid, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01);
  ap.channel = 6;
  ap.rssi = -40;
  ap.has_rsn = 0;
  ap.present = 1;

  len = wifi_sim_build_beacon(&ap, frame, sizeof(frame), 0x30);
  TEST_ASSERT(len > 36);
  /* frame control beacon */
  TEST_ASSERT(frame[0] == 0x80);
  TEST_ASSERT(frame[1] == 0x00);
  /* addr2/addr3 = bssid */
  TEST_ASSERT(memcmp(frame + 10, ap.bssid, 6) == 0);
  TEST_ASSERT(memcmp(frame + 16, ap.bssid, 6) == 0);
  /* SSID IE */
  pos = 36;
  while (pos + 2 <= (size_t)len) {
    uint8_t id = frame[pos];
    uint8_t ilen = frame[pos + 1];
    if (pos + 2 + ilen > (size_t)len) {
      break;
    }
    if (id == 0 && ilen == 9 && memcmp(frame + pos + 2, "atto-open", 9) == 0) {
      found_ssid = 1;
    }
    if (id == 3 && ilen == 1 && frame[pos + 2] == 6) {
      found_ds = 1;
    }
    pos += 2 + ilen;
  }
  TEST_ASSERT(found_ssid == 1);
  TEST_ASSERT(found_ds == 1);
}

static void test_wifi_sim_probe_resp_builder(void) {
  struct wifi_sim_ap ap;
  uint8_t frame[256];
  uint8_t dst[6];
  uint8_t src[6];
  int len;

  memset(&ap, 0, sizeof(ap));
  memcpy(ap.ssid, "atto-open", 10);
  set_mac(ap.bssid, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01);
  ap.channel = 1;
  ap.rssi = -20;
  ap.has_rsn = 0;
  ap.present = 1;
  set_mac(dst, 0x02, 0x77, 0x66, 0x55, 0x44, 0x01);
  set_mac(src, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01);

  len = wifi_sim_build_probe_resp(&ap, dst, src, frame, sizeof(frame), 0x10);
  TEST_ASSERT(len > 36);
  TEST_ASSERT(frame[0] == 0x50);
  TEST_ASSERT(frame[1] == 0x00);
  TEST_ASSERT(memcmp(frame + 4, dst, 6) == 0);
  TEST_ASSERT(memcmp(frame + 10, src, 6) == 0);
  TEST_ASSERT(memcmp(frame + 16, ap.bssid, 6) == 0);
  (void)rd_le16;
}

static void test_wifi_sim_scenario_tables(void) {
  /* Scenario selection is represented by the enum values used by the
   * simulator; verify the stable mapping. */
  TEST_ASSERT(WIFI_SIM_SCENARIO_OPEN == 0);
  TEST_ASSERT(WIFI_SIM_SCENARIO_TWO_AP == 1);
  TEST_ASSERT(WIFI_SIM_SCENARIO_DISAPPEAR == 2);
}

void test_wifi_sim(void) {
  test_wifi_sim_beacon_builder();
  test_wifi_sim_probe_resp_builder();
  test_wifi_sim_scenario_tables();
}
