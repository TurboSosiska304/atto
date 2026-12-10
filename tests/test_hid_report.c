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

static void build_touch_report(uint8_t *buf, size_t len, uint8_t tip,
                               uint8_t contact_id, uint16_t x, uint16_t y) {
  if (len < 7)
    return;
  buf[0] = 0x01; /* report id */
  buf[1] = (uint8_t)(tip ? 0x01U : 0x00U);
  buf[2] = contact_id;
  buf[3] = (uint8_t)(x & 0xffU);
  buf[4] = (uint8_t)((x >> 8) & 0xffU);
  buf[5] = (uint8_t)(y & 0xffU);
  buf[6] = (uint8_t)((y >> 8) & 0xffU);
}

static const uint8_t g_touch_desc[] = {
    0x05, 0x0d,       /* Usage Page (Digitizer) */
    0x09, 0x05,       /* Usage (Touch Pad) */
    0xa1, 0x01,       /* Collection (Application) */
    0x85, 0x01,       /* Report ID (1) */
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

void test_hid_report_decode_move_and_click(void) {
  struct hid2c_touchpad_report layout;
  struct i2c_hid_touch_state state;
  struct i2c_hid_touch_event ev[4];
  uint8_t report[7];
  size_t n;

  TEST_ASSERT(hid2c_parse_report_descriptor(g_touch_desc, sizeof(g_touch_desc),
                                            &layout));
  i2c_hid_touch_state_init(&state);

  /* First contact: tip down at (100,200). */
  build_touch_report(report, sizeof(report), 1, 0, 100, 200);
  n = i2c_hid_decode_report(&layout, report, sizeof(report), &state, ev, 4);
  TEST_ASSERT(n >= 1);
  TEST_ASSERT(ev[n - 1].type == I2C_HID_TOUCH_BUTTON);
  TEST_ASSERT(ev[n - 1].buttons == 1);

  /* Move to (120,210) while touching. */
  build_touch_report(report, sizeof(report), 1, 0, 120, 210);
  n = i2c_hid_decode_report(&layout, report, sizeof(report), &state, ev, 4);
  TEST_ASSERT(n >= 1);
  TEST_ASSERT(ev[0].type == I2C_HID_TOUCH_MOTION);
  TEST_ASSERT(ev[0].dx == 20);
  TEST_ASSERT(ev[0].dy == 10);

  /* Release. */
  build_touch_report(report, sizeof(report), 0, 0, 120, 210);
  n = i2c_hid_decode_report(&layout, report, sizeof(report), &state, ev, 4);
  TEST_ASSERT(n == 1);
  TEST_ASSERT(ev[0].type == I2C_HID_TOUCH_BUTTON);
  TEST_ASSERT(ev[0].buttons == 0);
}

void test_hid_report_decode_two_finger_scroll(void) {
  /*
   * Descriptor with contact count as an input field so the decoder can see
   * two active contacts.
   */
  static const uint8_t desc[] = {0x05, 0x0d, 0x09, 0x05, 0xa1, 0x01, 0x85, 0x01,
                                 0x09, 0x54, /* Contact count */
                                 0x15, 0x00, 0x25, 0x05, 0x75, 0x08, 0x95, 0x01,
                                 0x81, 0x02, /* Input */
                                 0x09, 0x22, 0xa1, 0x02, 0x09, 0x42, 0x15, 0x00,
                                 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02,
                                 0x75, 0x07, 0x95, 0x01, 0x81, 0x03, 0x09, 0x51,
                                 0x75, 0x08, 0x95, 0x01, 0x15, 0x00, 0x25, 0x0f,
                                 0x81, 0x02, 0x05, 0x01, 0x09, 0x30, 0x09, 0x31,
                                 0x16, 0x00, 0x00, 0x26, 0xff, 0x0f, 0x75, 0x10,
                                 0x95, 0x02, 0x81, 0x02, 0xc0, 0xc0};
  struct hid2c_touchpad_report layout;
  struct i2c_hid_touch_state state;
  struct i2c_hid_touch_event ev[4];
  uint8_t report[8];
  size_t n;

  TEST_ASSERT(hid2c_parse_report_descriptor(desc, sizeof(desc), &layout));
  i2c_hid_touch_state_init(&state);

  /* Two contacts down: count=2, tip=1, id=0, X=100, Y=100 */
  memset(report, 0, sizeof(report));
  report[0] = 0x01; /* report id */
  report[1] = 0x02; /* contact count */
  report[2] = 0x01; /* tip */
  report[3] = 0x00; /* contact id */
  report[4] = 100;  /* X lo */
  report[5] = 0;
  report[6] = 100; /* Y lo */
  report[7] = 0;
  n = i2c_hid_decode_report(&layout, report, sizeof(report), &state, ev, 4);
  TEST_ASSERT(n == 0); /* first two-finger frame establishes baseline */

  /* Move both fingers down by 10 (Y becomes 110) => scroll up */
  report[6] = 110;
  n = i2c_hid_decode_report(&layout, report, sizeof(report), &state, ev, 4);
  TEST_ASSERT(n == 1);
  TEST_ASSERT(ev[0].type == I2C_HID_TOUCH_SCROLL);
  TEST_ASSERT(ev[0].scroll == -10);
}

void test_hid_report_decode_malformed_short(void) {
  struct hid2c_touchpad_report layout;
  struct i2c_hid_touch_state state;
  struct i2c_hid_touch_event ev[4];
  uint8_t report[2] = {0x01, 0x01};
  size_t n;

  TEST_ASSERT(hid2c_parse_report_descriptor(g_touch_desc, sizeof(g_touch_desc),
                                            &layout));
  i2c_hid_touch_state_init(&state);

  /* Short report must not crash and must produce no motion. */
  n = i2c_hid_decode_report(&layout, report, sizeof(report), &state, ev, 4);
  TEST_ASSERT(n <= 1);
  if (n == 1)
    TEST_ASSERT(ev[0].type == I2C_HID_TOUCH_BUTTON);
}
