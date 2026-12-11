/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "../drivers/net/iwlwifi/iwl8265_fw.h"
#include "test.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static void wr_le32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xffU);
  p[1] = (uint8_t)((v >> 8) & 0xffU);
  p[2] = (uint8_t)((v >> 16) & 0xffU);
  p[3] = (uint8_t)((v >> 24) & 0xffU);
}

static void make_header(uint8_t *buf, uint32_t major, uint32_t minor,
                        uint32_t api) {
  uint32_t ver =
      ((major & 0xffU) << 24) | ((minor & 0xfffU) << 12) | (api & 0xfffU);
  memset(buf, 0, sizeof(struct iwl_ucode_tlv_header));
  wr_le32(buf + 0, 0);
  wr_le32(buf + 4, IWL_UCODE_TLV_MAGIC);
  memcpy(buf + 8, "iwlwifi-8265-36.ucode", 21);
  wr_le32(buf + 72, ver);
  wr_le32(buf + 76, 0x1234);
}

static size_t add_tlv(uint8_t *buf, size_t off, uint32_t type, uint32_t len,
                      const void *payload) {
  size_t pad = (4U - (len & 3U)) & 3U;
  wr_le32(buf + off, type);
  wr_le32(buf + off + 4, len);
  if (payload != NULL && len > 0)
    memcpy(buf + off + 8, payload, len);
  if (pad != 0)
    memset(buf + off + 8 + len, 0, pad);
  return off + 8 + len + pad;
}

void test_iwl_fw_header_only(void) {
  uint8_t img[sizeof(struct iwl_ucode_tlv_header)];
  struct iwl_fw_summary s;
  int rc;

  make_header(img, 36, 0x0abc, 17);
  rc = iwl_fw_parse(img, sizeof(img), &s);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(s.valid);
  TEST_ASSERT_EQ_UINT(36, s.major);
  TEST_ASSERT_EQ_UINT(0x0abc, s.minor);
  TEST_ASSERT_EQ_UINT(17, s.api);
  TEST_ASSERT_EQ_UINT(0x1234, s.build);
  TEST_ASSERT_EQ_UINT(0, s.tlv_count);
  TEST_ASSERT(strcmp(s.human_readable, "iwlwifi-8265-36.ucode") == 0);
}

void test_iwl_fw_tlvs(void) {
  uint8_t img[256];
  uint8_t payload[8];
  uint32_t num_cpu = 2;
  struct iwl_fw_summary s;
  size_t off;
  int rc;

  memset(img, 0, sizeof(img));
  make_header(img, 36, 1, 22);
  off = sizeof(struct iwl_ucode_tlv_header);
  memset(payload, 0xaa, sizeof(payload));
  off = add_tlv(img, off, IWL_UCODE_TLV_INST, 8, payload);
  off = add_tlv(img, off, IWL_UCODE_TLV_DATA, 4, payload);
  off = add_tlv(img, off, IWL_UCODE_TLV_NUM_OF_CPU, 4, &num_cpu);
  off = add_tlv(img, off, IWL_UCODE_TLV_FW_VERSION, 0, NULL);

  rc = iwl_fw_parse(img, off, &s);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT_EQ_UINT(4, s.tlv_count);
  TEST_ASSERT_EQ_UINT(1, s.inst_sections);
  TEST_ASSERT_EQ_UINT(1, s.data_sections);
  TEST_ASSERT_EQ_UINT(2, s.num_of_cpu);
  TEST_ASSERT_EQ_UINT(1, s.has_fw_version);
}

void test_iwl_fw_bad_magic(void) {
  uint8_t img[sizeof(struct iwl_ucode_tlv_header)];
  struct iwl_fw_summary s;

  make_header(img, 36, 1, 22);
  wr_le32(img + 4, 0xdeadbeefU);
  TEST_ASSERT_EQ_INT(-2, iwl_fw_parse(img, sizeof(img), &s));
}

void test_iwl_fw_bad_zero(void) {
  uint8_t img[sizeof(struct iwl_ucode_tlv_header)];
  struct iwl_fw_summary s;

  make_header(img, 36, 1, 22);
  wr_le32(img + 0, 1);
  TEST_ASSERT_EQ_INT(-2, iwl_fw_parse(img, sizeof(img), &s));
}

void test_iwl_fw_truncated_header(void) {
  uint8_t img[16];
  struct iwl_fw_summary s;

  memset(img, 0, sizeof(img));
  TEST_ASSERT_EQ_INT(-1, iwl_fw_parse(img, sizeof(img), &s));
  TEST_ASSERT_EQ_INT(-1, iwl_fw_parse(NULL, 0, &s));
}

void test_iwl_fw_truncated_tlv(void) {
  uint8_t img[sizeof(struct iwl_ucode_tlv_header) + 8];
  struct iwl_fw_summary s;

  memset(img, 0, sizeof(img));
  make_header(img, 36, 1, 22);
  wr_le32(img + sizeof(struct iwl_ucode_tlv_header), IWL_UCODE_TLV_INST);
  wr_le32(img + sizeof(struct iwl_ucode_tlv_header) + 4, 100);
  TEST_ASSERT_EQ_INT(-4, iwl_fw_parse(img, sizeof(img), &s));
}

void test_iwl_fw_trailing_garbage(void) {
  uint8_t img[sizeof(struct iwl_ucode_tlv_header) + 2];

  memset(img, 0, sizeof(img));
  make_header(img, 36, 1, 22);
  img[sizeof(struct iwl_ucode_tlv_header)] = 0;
  img[sizeof(struct iwl_ucode_tlv_header) + 1] = 1;
  TEST_ASSERT_EQ_INT(-6, iwl_fw_parse(img, sizeof(img), NULL));
}

void test_iwl_fw_path_default(void) {
  TEST_ASSERT(
      strcmp(iwl8265_firmware_default_name(), "iwlwifi-8265-36.ucode") == 0);
  TEST_ASSERT(strcmp(iwl8265_firmware_default_path(),
                     "/lib/firmware/iwlwifi-8265-36.ucode") == 0);
}

void test_iwl_fw_version_and_sections(void) {
  uint8_t img[512];
  uint8_t sec_payload[16];
  uint32_t ver[3];
  struct iwl_fw_summary sum;
  size_t off;
  int rc;

  memset(img, 0, sizeof(img));
  memset(sec_payload, 0x5a, sizeof(sec_payload));
  make_header(img, 36, 0, 0);
  off = sizeof(struct iwl_ucode_tlv_header);

  ver[0] = 36;    /* major */
  ver[1] = 24193; /* minor/build-like */
  ver[2] = 36;    /* api */
  /* TLV type 36 = FW_VERSION */
  off = add_tlv(img, off, 36, 12, ver);

  /* SEC_RT (19) and SEC_INIT (20) */
  off = add_tlv(img, off, 19, 16, sec_payload);
  off = add_tlv(img, off, 19, 8, sec_payload);
  off = add_tlv(img, off, 20, 16, sec_payload);
  off = add_tlv(img, off, 21, 4, sec_payload);
  off = add_tlv(img, off, 34, 4, sec_payload);

  rc = iwl_fw_parse(img, off, &sum);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(sum.has_fw_version != 0);
  TEST_ASSERT_EQ_UINT(36, sum.fw_ver_major);
  TEST_ASSERT_EQ_UINT(24193, sum.fw_ver_minor);
  TEST_ASSERT_EQ_UINT(36, sum.fw_ver_api);
  TEST_ASSERT_EQ_UINT(2, sum.sec_rt_sections);
  TEST_ASSERT_EQ_UINT(24, sum.sec_rt_bytes);
  TEST_ASSERT_EQ_UINT(1, sum.sec_init_sections);
  TEST_ASSERT_EQ_UINT(16, sum.sec_init_bytes);
  TEST_ASSERT_EQ_UINT(1, sum.sec_wowlan_sections);
  TEST_ASSERT_EQ_UINT(4, sum.sec_wowlan_bytes);
  TEST_ASSERT_EQ_UINT(1, sum.sec_rtf_sections);
  TEST_ASSERT_EQ_UINT(4, sum.sec_rtf_bytes);
}

void test_iwl_fw_collect_sections(void) {
  uint8_t img[512];
  uint8_t payload[20];
  struct iwl_fw_section_info secs[8];
  uint32_t count = 0;
  size_t off;
  int rc;

  memset(img, 0, sizeof(img));
  memset(payload, 0, sizeof(payload));
  /* devoff = 0x1234, then 16 bytes data */
  payload[0] = 0x34;
  payload[1] = 0x12;
  payload[2] = 0x00;
  payload[3] = 0x00;
  for (off = 4; off < 20; off++)
    payload[off] = (uint8_t)off;

  make_header(img, 36, 0, 0);
  off = sizeof(struct iwl_ucode_tlv_header);
  off = add_tlv(img, off, 19 /* SEC_RT */, 20, payload); /* 4+16 */
  off = add_tlv(img, off, 20 /* SEC_INIT */, 20, payload);

  rc = iwl_fw_collect_sections(img, off, IWL_UCODE_TLV_SEC_RT, secs, 8, &count);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT_EQ_UINT(1, count);
  TEST_ASSERT_EQ_UINT(19, secs[0].type);
  TEST_ASSERT_EQ_UINT(0x1234, secs[0].offset);
  TEST_ASSERT_EQ_UINT(16, secs[0].len);
  TEST_ASSERT_EQ_UINT(4, secs[0].data[0]);

  rc = iwl_fw_collect_sections(img, off, IWL_UCODE_TLV_SEC_INIT, secs, 8,
                               &count);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT_EQ_UINT(1, count);
  TEST_ASSERT_EQ_UINT(20, secs[0].type);
}

void test_iwl_fw_section_matches_init_only(void) {
  TEST_ASSERT(
      iwl_fw_section_matches(IWL_UCODE_TLV_SEC_INIT, IWL_UCODE_TLV_SEC_INIT));
  TEST_ASSERT(
      !iwl_fw_section_matches(IWL_UCODE_TLV_SEC_RT, IWL_UCODE_TLV_SEC_INIT));
  TEST_ASSERT(!iwl_fw_section_matches(IWL_UCODE_TLV_SEC_WOWLAN,
                                      IWL_UCODE_TLV_SEC_INIT));
  TEST_ASSERT(!iwl_fw_section_matches(IWL_UCODE_TLV_SEC_RT_USNIFFER,
                                      IWL_UCODE_TLV_SEC_INIT));
}

void test_iwl_fw_chunk_count(void) {
  TEST_ASSERT_EQ_UINT(1, iwl_fw_chunk_count(696, 131072));
  TEST_ASSERT_EQ_UINT(1, iwl_fw_chunk_count(38304, 131072));
  TEST_ASSERT_EQ_UINT(3, iwl_fw_chunk_count(327680, 131072));
  TEST_ASSERT_EQ_UINT(0, iwl_fw_chunk_count(0, 131072));
  TEST_ASSERT_EQ_UINT(1, iwl_fw_chunk_count(131072, 131072));
  TEST_ASSERT_EQ_UINT(2, iwl_fw_chunk_count(131073, 131072));
  TEST_ASSERT_EQ_UINT(0, iwl_fw_chunk_count(10, 0));
}

void test_iwl_rx_release_wptr(void) {
  /*
   * Reference (OpenBSD iwm_notif_intr, 8000 legacy RX):
   * hw = (hw == 0) ? count - 1 : hw - 1; wptr = hw & ~7.
   * Used unconditionally, including zero-consumed drain passes.
   */
  TEST_ASSERT_EQ_UINT(24, iwl_rx_release_wptr(0, 32));
  TEST_ASSERT_EQ_UINT(0, iwl_rx_release_wptr(1, 32));
  TEST_ASSERT_EQ_UINT(0, iwl_rx_release_wptr(8, 32));
  TEST_ASSERT_EQ_UINT(8, iwl_rx_release_wptr(9, 32));
  TEST_ASSERT_EQ_UINT(24, iwl_rx_release_wptr(31, 32));
  TEST_ASSERT_EQ_UINT(248, iwl_rx_release_wptr(0, 256));
  TEST_ASSERT_EQ_UINT(248, iwl_rx_release_wptr(255, 256));
  TEST_ASSERT_EQ_UINT(0, iwl_rx_release_wptr(1, 256));
  TEST_ASSERT_EQ_UINT(0, iwl_rx_release_wptr(8, 256));
  TEST_ASSERT_EQ_UINT(8, iwl_rx_release_wptr(16, 256));
  TEST_ASSERT_EQ_UINT(240, iwl_rx_release_wptr(248, 256));
  TEST_ASSERT_EQ_UINT(0, iwl_rx_release_wptr(5, 0));
}

static void wr16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}
static void wr32p(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xffU);
  p[1] = (uint8_t)((v >> 8) & 0xffU);
  p[2] = (uint8_t)((v >> 16) & 0xffU);
  p[3] = (uint8_t)((v >> 24) & 0xffU);
}

void test_iwl_rx_parse_packet_alive(void) {
  uint8_t buf[64];
  struct iwl_rx_pkt_info info;
  int rc;

  memset(buf, 0, sizeof(buf));
  /* len_n_flags: frame len = 4 (cmd hdr) + 32 (alive payload) = 36 */
  wr32p(buf + 0, 36);
  buf[4] = 0x01; /* IWM_ALIVE */
  buf[5] = 0x00;
  wr16(buf + 6, 0x1234);
  /* alive payload */
  wr16(buf + 8 + 0, 0xCAFE);       /* status */
  wr16(buf + 8 + 2, 0);            /* flags */
  wr32p(buf + 8 + 24, 0x11110000); /* error_event_table_ptr */
  wr32p(buf + 8 + 28, 0x22220000); /* log_event_table_ptr */
  wr32p(buf + 8 + 44, 0x33330000); /* scd_base_ptr */

  rc = iwl_rx_parse_packet(buf, sizeof(buf), &info);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT_EQ_UINT(36, info.len);
  TEST_ASSERT_EQ_UINT(0x01, info.cmd);
  TEST_ASSERT_EQ_UINT(0x1234, info.seq);
  TEST_ASSERT_EQ_UINT(32, info.payload_len);
  TEST_ASSERT(info.payload == buf + 8);
}

void test_iwl_rx_parse_packet_truncated(void) {
  uint8_t buf[16];
  struct iwl_rx_pkt_info info;
  int rc;
  memset(buf, 0, sizeof(buf));
  wr32p(buf, 20); /* claims 20 but buffer too small */
  rc = iwl_rx_parse_packet(buf, 16, &info);
  TEST_ASSERT(rc < 0);
}

void test_iwl_rx_parse_alive_bad_status(void) {
  uint8_t payload[48];
  struct iwl_alive_info alive;
  int rc;
  memset(payload, 0, sizeof(payload));
  wr16(payload + 0, 0xDEAD);
  wr32p(payload + 24, 0x10);
  wr32p(payload + 28, 0x20);
  wr32p(payload + 44, 0x30);
  rc = iwl_rx_parse_alive(payload, sizeof(payload), &alive);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT_EQ_UINT(0xDEAD, alive.status);
  TEST_ASSERT_EQ_UINT(0x10, alive.error_event_table_ptr);
  TEST_ASSERT_EQ_UINT(0x20, alive.log_event_table_ptr);
  TEST_ASSERT_EQ_UINT(0x30, alive.scd_base_ptr);
}

void test_iwl_rx_parse_alive_truncated(void) {
  uint8_t payload[16];
  struct iwl_alive_info alive;
  memset(payload, 0, sizeof(payload));
  TEST_ASSERT(iwl_rx_parse_alive(payload, sizeof(payload), &alive) < 0);
}

void test_iwl_hw_if_config_value(void) {
  uint32_t v;
  uint32_t mask = iwl_hw_if_config_mask();

  /*
   * X1 case: hw_rev=0x230, phy_sku=0x330010.
   * hw_rev STEP=(0x230&0xC)>>2=0, DASH=(0x230&0x3)>>0=0.
   * phy_sku TYPE=(0x330010&0x3)=0, STEP=(0x330010&0xC)>>2=0,
   *         DASH=(0x330010&0x30)>>4=1.
   * => MAC_STEP=0, MAC_DASH=0, PHY_TYPE=0, PHY_STEP=0, PHY_DASH=1 -> 0x1000.
   */
  v = iwl_hw_if_config_value(0x230U, 0x00330010U);
  TEST_ASSERT_EQ_UINT(0x00001000U, v);
  TEST_ASSERT((v & ~mask) == 0);

  /* Nonzero MAC dash: hw_rev dash=1, step=0. */
  v = iwl_hw_if_config_value(0x1U, 0x0U);
  TEST_ASSERT_EQ_UINT(0x00000001U, v);
  TEST_ASSERT((v & ~mask) == 0);

  /* Nonzero MAC step: hw_rev step=3 (bits 3:2), dash=0 => 0xC. */
  v = iwl_hw_if_config_value(0xCU, 0x0U);
  TEST_ASSERT_EQ_UINT(0x0000000CU, v);
  TEST_ASSERT((v & ~mask) == 0);

  /* Non-zero radio type/step/dash: type=1, step=2, dash=3. */
  v = iwl_hw_if_config_value(0x0U, (1U << 0) | (2U << 2) | (3U << 4));
  TEST_ASSERT_EQ_UINT((1U << 10) | (2U << 14) | (3U << 12), v);
  TEST_ASSERT((v & ~mask) == 0);

  /* Zero/absent PHY SKU. */
  v = iwl_hw_if_config_value(0x230U, 0x0U);
  TEST_ASSERT_EQ_UINT(0x00000000U, v);
  TEST_ASSERT((v & ~mask) == 0);

  /* Mask itself must not include unknown bits outside documented fields. */
  TEST_ASSERT_EQ_UINT(0x0000FF0FU, mask);
}

void test_iwl_fw_phy_sku_tlv(void) {
  uint8_t img[256];
  uint8_t payload[4];
  struct iwl_fw_summary s;
  size_t off;
  int rc;

  memset(img, 0, sizeof(img));
  memset(payload, 0, sizeof(payload));
  payload[0] = 0x34;
  payload[1] = 0x12;
  payload[2] = 0x00;
  payload[3] = 0x00;
  make_header(img, 36, 0, 0);
  off = sizeof(struct iwl_ucode_tlv_header);
  off = add_tlv(img, off, 23 /* PHY_SKU */, 4, payload);
  rc = iwl_fw_parse(img, off, &s);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(s.has_phy_sku);
  TEST_ASSERT_EQ_UINT(0x00001234, s.phy_sku);
}

void test_iwl_fw_padding_at_end(void) {
  uint8_t img[sizeof(struct iwl_ucode_tlv_header) + 8 + 3];
  struct iwl_fw_summary s;
  size_t off;

  memset(img, 0, sizeof(img));
  make_header(img, 36, 1, 22);
  off = sizeof(struct iwl_ucode_tlv_header);
  /* Length 3 means 1 byte padding would be needed, but buffer ends exactly
   * after payload (no room for padding). Must fail. */
  wr_le32(img + off, IWL_UCODE_TLV_PROBE_MAX_LEN);
  wr_le32(img + off + 4, 3);
  img[off + 8] = 1;
  img[off + 9] = 2;
  img[off + 10] = 3;
  TEST_ASSERT_EQ_INT(-5, iwl_fw_parse(img, sizeof(img), &s));

  /* Aligned length exactly at end is valid. */
  memset(img, 0, sizeof(img));
  make_header(img, 36, 1, 22);
  off = sizeof(struct iwl_ucode_tlv_header);
  wr_le32(img + off, IWL_UCODE_TLV_PROBE_MAX_LEN);
  wr_le32(img + off + 4, 4);
  TEST_ASSERT_EQ_INT(
      0, iwl_fw_parse(img, sizeof(struct iwl_ucode_tlv_header) + 12, &s));
  TEST_ASSERT_EQ_UINT(1, s.tlv_count);
}

void test_iwl_fw_cpu_loader_stops_at_separators(void) {
  /* CPU1/CPU2 separator stops loading (checked before type filter). */
  TEST_ASSERT_EQ_INT(IWL_FW_SECTION_STOP_CPU1_CPU2,
                     iwl_fw_classify_cpu_section(IWL_FW_CPU1_CPU2_SEPARATOR,
                                                 IWL_UCODE_TLV_SEC_RT,
                                                 IWL_UCODE_TLV_SEC_RT, true));
  /* Paging separator stops loading. */
  TEST_ASSERT_EQ_INT(IWL_FW_SECTION_STOP_PAGING,
                     iwl_fw_classify_cpu_section(IWL_FW_PAGING_SEPARATOR,
                                                 IWL_UCODE_TLV_SEC_RT,
                                                 IWL_UCODE_TLV_SEC_RT, true));
  /* Non-matching type is skipped (not loaded). */
  TEST_ASSERT_EQ_INT(IWL_FW_SECTION_SKIP,
                     iwl_fw_classify_cpu_section(0x1000, IWL_UCODE_TLV_SEC_INIT,
                                                 IWL_UCODE_TLV_SEC_RT, true));
  /* Matching CPU section is loaded. */
  TEST_ASSERT_EQ_INT(IWL_FW_SECTION_LOAD,
                     iwl_fw_classify_cpu_section(0x1000, IWL_UCODE_TLV_SEC_RT,
                                                 IWL_UCODE_TLV_SEC_RT, true));

  /* Sequence model: paging separator must prevent loading paging data. */
  {
    struct {
      uint32_t offset;
      uint32_t type;
      bool has_data;
    } secs[] = {
        {0x00010000U, IWL_UCODE_TLV_SEC_RT, true},
        {IWL_FW_PAGING_SEPARATOR, IWL_UCODE_TLV_SEC_RT, true},
        {0x80458000U, IWL_UCODE_TLV_SEC_RT,
         true}, /* paging data - must not be CPU-loaded */
    };
    enum iwl_fw_section_action a0 = iwl_fw_classify_cpu_section(
        secs[0].offset, secs[0].type, IWL_UCODE_TLV_SEC_RT, secs[0].has_data);
    enum iwl_fw_section_action a1 = iwl_fw_classify_cpu_section(
        secs[1].offset, secs[1].type, IWL_UCODE_TLV_SEC_RT, secs[1].has_data);

    /* a2 would classify as LOAD if evaluated, but loader breaks at a1. */
    TEST_ASSERT_EQ_INT(IWL_FW_SECTION_LOAD, a0);
    TEST_ASSERT_EQ_INT(IWL_FW_SECTION_STOP_PAGING, a1);
    TEST_ASSERT_EQ_INT(IWL_FW_SECTION_LOAD,
                       iwl_fw_classify_cpu_section(secs[2].offset, secs[2].type,
                                                   IWL_UCODE_TLV_SEC_RT,
                                                   secs[2].has_data));
  }
}

void test_iwl_fw_per_type_sections_ignore_other_type_separators(void) {
  uint8_t img[1024];
  uint8_t init_data[20];
  uint8_t rt_data[20];
  uint8_t sep_cpu[4];
  uint8_t sep_page[4];
  struct iwl_fw_section_info init_secs[8];
  struct iwl_fw_section_info rt_secs[8];
  uint32_t count = 0;
  size_t off;
  int rc;

  memset(img, 0, sizeof(img));
  memset(init_data, 0, sizeof(init_data));
  memset(rt_data, 0, sizeof(rt_data));

  /* INIT section at 0x10000 */
  init_data[0] = 0x00;
  init_data[1] = 0x00;
  init_data[2] = 0x01;
  init_data[3] = 0x00;
  init_data[4] = 0x11;

  /* RT section at 0x20000 */
  rt_data[0] = 0x00;
  rt_data[1] = 0x00;
  rt_data[2] = 0x02;
  rt_data[3] = 0x00;
  rt_data[4] = 0x22;

  /* CPU1/CPU2 separator marker (devoff only). */
  sep_cpu[0] = 0xCC;
  sep_cpu[1] = 0xCC;
  sep_cpu[2] = 0xFF;
  sep_cpu[3] = 0xFF;

  /* Paging separator marker (devoff only). */
  sep_page[0] = 0xBB;
  sep_page[1] = 0xBB;
  sep_page[2] = 0xAA;
  sep_page[3] = 0xAA;

  make_header(img, 36, 0, 0);
  off = sizeof(struct iwl_ucode_tlv_header);
  /* Interleaved: INIT cpu1, RT separator (wrong type for INIT load),
   * INIT cpu1/cpu2 separator, INIT cpu2, INIT paging separator,
   * RT section, RT paging separator. */
  off = add_tlv(img, off, IWL_UCODE_TLV_SEC_INIT, 20, init_data);
  off = add_tlv(img, off, IWL_UCODE_TLV_SEC_RT, 4, sep_cpu);
  off = add_tlv(img, off, IWL_UCODE_TLV_SEC_INIT, 4, sep_cpu);
  init_data[0] = 0x00;
  init_data[1] = 0x10;
  init_data[2] = 0x01;
  init_data[3] = 0x00;
  off = add_tlv(img, off, IWL_UCODE_TLV_SEC_INIT, 20, init_data);
  off = add_tlv(img, off, IWL_UCODE_TLV_SEC_INIT, 4, sep_page);
  off = add_tlv(img, off, IWL_UCODE_TLV_SEC_RT, 20, rt_data);
  off = add_tlv(img, off, IWL_UCODE_TLV_SEC_RT, 4, sep_page);

  rc = iwl_fw_collect_sections(img, off, IWL_UCODE_TLV_SEC_INIT, init_secs, 8,
                               &count);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT_EQ_UINT(4, count);
  TEST_ASSERT_EQ_UINT(0x00010000U, init_secs[0].offset);
  TEST_ASSERT_EQ_UINT(IWL_FW_CPU1_CPU2_SEPARATOR, init_secs[1].offset);
  TEST_ASSERT_EQ_UINT(0x00011000U, init_secs[2].offset);
  TEST_ASSERT_EQ_UINT(IWL_FW_PAGING_SEPARATOR, init_secs[3].offset);

  rc = iwl_fw_collect_sections(img, off, IWL_UCODE_TLV_SEC_RT, rt_secs, 8,
                               &count);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT_EQ_UINT(3, count);
  TEST_ASSERT_EQ_UINT(IWL_FW_CPU1_CPU2_SEPARATOR, rt_secs[0].offset);
  TEST_ASSERT_EQ_UINT(0x00020000U, rt_secs[1].offset);
  TEST_ASSERT_EQ_UINT(IWL_FW_PAGING_SEPARATOR, rt_secs[2].offset);

  /* INIT loader sees only INIT entries, so RT separator does not stop it;
   * it stops at INIT paging separator and never loads paging data. */
  TEST_ASSERT_EQ_INT(IWL_FW_SECTION_LOAD,
                     iwl_fw_classify_cpu_section(init_secs[0].offset,
                                                 init_secs[0].type,
                                                 IWL_UCODE_TLV_SEC_INIT, true));
  TEST_ASSERT_EQ_INT(IWL_FW_SECTION_STOP_CPU1_CPU2,
                     iwl_fw_classify_cpu_section(init_secs[1].offset,
                                                 init_secs[1].type,
                                                 IWL_UCODE_TLV_SEC_INIT, true));
  TEST_ASSERT_EQ_INT(IWL_FW_SECTION_LOAD,
                     iwl_fw_classify_cpu_section(init_secs[2].offset,
                                                 init_secs[2].type,
                                                 IWL_UCODE_TLV_SEC_INIT, true));
  TEST_ASSERT_EQ_INT(IWL_FW_SECTION_STOP_PAGING,
                     iwl_fw_classify_cpu_section(init_secs[3].offset,
                                                 init_secs[3].type,
                                                 IWL_UCODE_TLV_SEC_INIT, true));
}

void test_iwl_fw_errlog_ptr_tlvs(void) {
  uint8_t img[sizeof(struct iwl_ucode_tlv_header) + 12 * 6];
  struct iwl_fw_summary s;
  size_t off;
  uint8_t p4[4];
  int rc;

  memset(img, 0, sizeof(img));
  make_header(img, 36, 0, 0);
  off = sizeof(struct iwl_ucode_tlv_header);

  wr_le32(p4, 0x00a1b2c3U);
  off = add_tlv(img, off, IWL_UCODE_TLV_INIT_ERRLOG_PTR, 4, p4);
  wr_le32(p4, 0x00d4e5f6U);
  off = add_tlv(img, off, IWL_UCODE_TLV_RUNT_ERRLOG_PTR, 4, p4);
  wr_le32(p4, 0x00112233U);
  off = add_tlv(img, off, IWL_UCODE_TLV_INIT_EVTLOG_PTR, 4, p4);
  wr_le32(p4, 0x00445566U);
  off = add_tlv(img, off, IWL_UCODE_TLV_RUNT_EVTLOG_PTR, 4, p4);
  wr_le32(p4, 256U);
  off = add_tlv(img, off, IWL_UCODE_TLV_INIT_EVTLOG_SIZE, 4, p4);
  wr_le32(p4, 512U);
  off = add_tlv(img, off, IWL_UCODE_TLV_RUNT_EVTLOG_SIZE, 4, p4);

  rc = iwl_fw_parse(img, off, &s);
  TEST_ASSERT_EQ_INT(0, rc);
  TEST_ASSERT(s.has_init_errlog_ptr);
  TEST_ASSERT_EQ_UINT(0x00a1b2c3U, s.init_errlog_ptr);
  TEST_ASSERT(s.has_runt_errlog_ptr);
  TEST_ASSERT_EQ_UINT(0x00d4e5f6U, s.runt_errlog_ptr);
  TEST_ASSERT(s.has_init_evtlog_ptr);
  TEST_ASSERT_EQ_UINT(0x00112233U, s.init_evtlog_ptr);
  TEST_ASSERT(s.has_runt_evtlog_ptr);
  TEST_ASSERT_EQ_UINT(0x00445566U, s.runt_evtlog_ptr);
  TEST_ASSERT(s.has_init_evtlog_size);
  TEST_ASSERT_EQ_UINT(256U, s.init_evtlog_size);
  TEST_ASSERT(s.has_runt_evtlog_size);
  TEST_ASSERT_EQ_UINT(512U, s.runt_evtlog_size);
}

void test_iwl_fw_first_diff(void) {
  const uint8_t a[] = {1, 2, 3, 4, 5};
  const uint8_t b[] = {1, 2, 3, 4, 5};
  const uint8_t c[] = {1, 2, 9, 4, 5};

  TEST_ASSERT_EQ_INT(-1, iwl_fw_first_diff(a, b, 5));
  TEST_ASSERT_EQ_INT(2, iwl_fw_first_diff(a, c, 5));
  TEST_ASSERT_EQ_INT(-1, iwl_fw_first_diff(a, c, 2));
  TEST_ASSERT_EQ_INT(-1, iwl_fw_first_diff(NULL, NULL, 0));
}
