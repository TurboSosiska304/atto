/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/i2c_hid.h>

#include "test.h"

#include <stdint.h>

void test_hid_report_touchpad_descriptor(void) {
  static const uint8_t desc[] = {
      0x05, 0x0d,       /* Usage Page (Digitizer) */
      0x09, 0x05,       /* Usage (Touch Pad) */
      0xa1, 0x01,       /* Collection (Application) */
      0x85, 0x01,       /* Report ID (1) */
      0x09, 0x54,       /* Usage (Contact count) */
      0x15, 0x00,       /* Logical Min 0 */
      0x25, 0x05,       /* Logical Max 5 */
      0x75, 0x08,       /* Report Size 8 */
      0x95, 0x01,       /* Report Count 1 */
      0xb1, 0x02,       /* Feature (Data,Var,Abs) */
      0x05, 0x0d,       /* Usage Page (Digitizer) */
      0x09, 0x22,       /* Usage (Finger) */
      0xa1, 0x02,       /* Collection (Logical) */
      0x09, 0x42,       /* Usage (Tip switch) */
      0x15, 0x00,       /* Logical Min 0 */
      0x25, 0x01,       /* Logical Max 1 */
      0x75, 0x01,       /* Report Size 1 */
      0x95, 0x01,       /* Report Count 1 */
      0x81, 0x02,       /* Input (Data,Var,Abs) */
      0x75, 0x07,       /* Report Size 7 (padding) */
      0x95, 0x01,       /* Report Count 1 */
      0x81, 0x03,       /* Input (Const,Var,Abs) */
      0x09, 0x51,       /* Usage (Contact identifier) */
      0x75, 0x08,       /* Report Size 8 */
      0x95, 0x01,       /* Report Count 1 */
      0x15, 0x00,       /* Logical Min 0 */
      0x25, 0x0f,       /* Logical Max 15 */
      0x81, 0x02,       /* Input (Data,Var,Abs) */
      0x05, 0x01,       /* Usage Page (Generic Desktop) */
      0x09, 0x30,       /* Usage (X) */
      0x09, 0x31,       /* Usage (Y) */
      0x16, 0x00, 0x00, /* Logical Min 0 */
      0x26, 0xff, 0x0f, /* Logical Max 4095 */
      0x75, 0x10,       /* Report Size 16 */
      0x95, 0x02,       /* Report Count 2 */
      0x81, 0x02,       /* Input (Data,Var,Abs) */
      0xc0,             /* End Collection */
      0xc0,             /* End Collection */
  };
  struct hid2c_touchpad_report report;

  TEST_ASSERT(hid2c_parse_report_descriptor(desc, sizeof(desc), &report));
  TEST_ASSERT(report.found);
  TEST_ASSERT(report.tip.usage_page == 0x0d);
  TEST_ASSERT(report.tip.usage == 0x42);
  TEST_ASSERT(report.tip.bit_size == 1);
  TEST_ASSERT(report.contact_id.usage == 0x51);
  TEST_ASSERT(report.contact_id.bit_size == 8);
  TEST_ASSERT(report.x.usage_page == 0x01);
  TEST_ASSERT(report.x.usage == 0x30);
  TEST_ASSERT(report.x.bit_size == 16);
  TEST_ASSERT(report.x.logical_max == 4095);
  TEST_ASSERT(report.y.usage == 0x31);
}

void test_hid_report_rejects_empty(void) {
  struct hid2c_touchpad_report report;

  TEST_ASSERT(!hid2c_parse_report_descriptor((const uint8_t *)0, 0, &report));
}
