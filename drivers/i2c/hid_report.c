/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/i2c_hid.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static int32_t hid2c_item_signed(const uint8_t *data, size_t size) {
  uint32_t value = 0;
  size_t i;

  for (i = 0; i < size && i < 4; i++)
    value |= (uint32_t)data[i] << (8U * i);
  if (size == 1)
    return (int32_t)(int8_t)value;
  if (size == 2)
    return (int32_t)(int16_t)value;
  return (int32_t)value;
}

static uint32_t hid2c_item_unsigned(const uint8_t *data, size_t size) {
  uint32_t value = 0;
  size_t i;

  for (i = 0; i < size && i < 4; i++)
    value |= (uint32_t)data[i] << (8U * i);
  return value;
}

static void hid2c_field_reset(struct hid2c_field *f) {
  memset(f, 0, sizeof(*f));
}

static void hid2c_consider_field(struct hid2c_touchpad_report *out,
                                 const struct hid2c_field *f) {
  if (out == NULL || f == NULL)
    return;
  if (f->usage_page == 0x0dU && f->usage == 0x42U && !out->tip.report_count) {
    out->tip = *f;
    out->found = true;
  } else if (f->usage_page == 0x0dU && f->usage == 0x51U &&
             !out->contact_id.report_count) {
    out->contact_id = *f;
    out->found = true;
  } else if (f->usage_page == 0x0dU && f->usage == 0x54U &&
             !out->contact_count.report_count) {
    out->contact_count = *f;
    out->found = true;
  } else if (f->usage_page == 0x01U && f->usage == 0x30U &&
             !out->x.report_count) {
    out->x = *f;
  } else if (f->usage_page == 0x01U && f->usage == 0x31U &&
             !out->y.report_count) {
    out->y = *f;
  }
}

bool hid2c_parse_report_descriptor(const uint8_t *desc, size_t len,
                                   struct hid2c_touchpad_report *out) {
  size_t i = 0;
  uint32_t usage_page = 0;
  uint32_t usages[16];
  size_t usage_count = 0;
  uint32_t usage_min = 0;
  uint32_t usage_max = 0;
  bool have_usage_range = false;
  int32_t logical_min = 0;
  int32_t logical_max = 0;
  uint32_t report_size = 0;
  uint32_t report_count = 0;
  uint32_t report_id = 0;
  uint16_t bit_offset = 0;
  uint16_t current_report = 0;
  uint32_t top_usage_page = 0;
  uint32_t top_usage = 0;
  uint32_t collection_stack[8];
  size_t collection_depth = 0;

  if (desc == NULL || out == NULL)
    return false;
  memset(out, 0, sizeof(*out));

  while (i < len) {
    uint8_t prefix = desc[i++];
    uint8_t size_code;
    size_t data_len;
    const uint8_t *data;
    uint8_t type;
    uint8_t tag;
    uint32_t value;

    if (prefix == 0xfeU) {
      if (i + 2 > len)
        break;
      data_len = desc[i];
      i += 2U + data_len;
      continue;
    }

    size_code = prefix & 0x3U;
    data_len = (size_code == 3U) ? 4U : size_code;
    if (i + data_len > len)
      break;
    data = desc + i;
    i += data_len;
    type = (uint8_t)((prefix >> 2) & 0x3U);
    tag = (uint8_t)((prefix >> 4) & 0xfU);
    value = hid2c_item_unsigned(data, data_len);

    if (type == 1U) {
      switch (tag) {
      case 0x0U:
        usage_page = value;
        break;
      case 0x1U:
        logical_min = hid2c_item_signed(data, data_len);
        break;
      case 0x2U:
        logical_max = hid2c_item_signed(data, data_len);
        break;
      case 0x7U:
        report_size = value;
        break;
      case 0x8U:
        report_id = value;
        if (current_report != (uint16_t)report_id) {
          current_report = (uint16_t)report_id;
          bit_offset = 0;
        }
        break;
      case 0x9U:
        report_count = value;
        break;
      default:
        break;
      }
    } else if (type == 2U) {
      switch (tag) {
      case 0x0U:
        if (usage_count < 16U)
          usages[usage_count++] = value;
        break;
      case 0x1U:
        usage_min = value;
        have_usage_range = true;
        break;
      case 0x2U:
        usage_max = value;
        if (have_usage_range) {
          uint32_t u;

          for (u = usage_min; u <= usage_max && usage_count < 16U; u++)
            usages[usage_count++] = u;
          have_usage_range = false;
        }
        break;
      default:
        break;
      }
    } else if (type == 0U) {
      if (tag == 0x8U) {
        uint32_t n;
        bool constant = (value & 0x1U) != 0U;
        bool is_array = (value & 0x2U) == 0U;

        for (n = 0; n < report_count; n++) {
          struct hid2c_field field;
          uint32_t usage = 0;

          hid2c_field_reset(&field);
          if (n < usage_count)
            usage = usages[n];
          else if (usage_count > 0U)
            usage = usages[usage_count - 1U];
          field.usage_page = (uint16_t)usage_page;
          field.usage = (uint16_t)usage;
          field.report_id = (uint16_t)report_id;
          field.bit_offset = bit_offset;
          field.bit_size = (uint16_t)report_size;
          field.report_count = 1;
          field.logical_min = logical_min;
          field.logical_max = logical_max;
          field.is_signed = logical_min < 0;

          if (!constant && !is_array) {
            bool in_digitizer_contact =
                (collection_depth > 0U && top_usage_page == 0x0dU &&
                 (top_usage == 0x05U || top_usage == 0x22U));

            if (in_digitizer_contact || usage_page == 0x01U ||
                (usage_page == 0x0dU && (usage == 0x54U))) {
              if (out->report_id == 0U && field.report_id != 0U)
                out->report_id = field.report_id;
              hid2c_consider_field(out, &field);
            }
          }

          bit_offset = (uint16_t)(bit_offset + report_size);
          if (out->report_bits < bit_offset)
            out->report_bits = bit_offset;
        }

        usage_count = 0;
        have_usage_range = false;
      } else if (tag == 0x9U || tag == 0xbU) {
        bit_offset = (uint16_t)(bit_offset + report_size * report_count);
        usage_count = 0;
        have_usage_range = false;
      } else if (tag == 0xaU) {
        uint32_t usage = (usage_count > 0U) ? usages[0] : 0;

        if (collection_depth < 8U) {
          collection_stack[collection_depth] = (usage_page << 16) | usage;
          collection_depth++;
        }
        top_usage_page = usage_page;
        top_usage = usage;
        usage_count = 0;
        have_usage_range = false;
      } else if (tag == 0xcU) {
        if (collection_depth > 0U) {
          uint32_t topv;

          collection_depth--;
          topv = (collection_depth > 0U)
                     ? collection_stack[collection_depth - 1U]
                     : 0U;
          top_usage_page = topv >> 16;
          top_usage = topv & 0xffffU;
        }
        usage_count = 0;
        have_usage_range = false;
      }
    }
  }

  return out->found || out->x.report_count != 0U || out->y.report_count != 0U;
}
