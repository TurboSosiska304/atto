/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "iwl8265_fw.h"

#include <stddef.h>
#include <stdint.h>

static uint32_t rd_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static void clear_summary(struct iwl_fw_summary *out) {
  size_t i;
  uint8_t *p = (uint8_t *)out;

  for (i = 0; i < sizeof(*out); i++)
    p[i] = 0;
}

int iwl_fw_parse(const void *data, size_t size, struct iwl_fw_summary *out) {
  const uint8_t *buf = (const uint8_t *)data;
  struct iwl_fw_summary local;
  size_t offset;
  size_t tlv_end;

  if (out != NULL)
    clear_summary(out);
  clear_summary(&local);

  if (buf == NULL || size < sizeof(struct iwl_ucode_tlv_header))
    return -1;

  {
    uint32_t zero = rd_le32(buf + 0);
    uint32_t magic = rd_le32(buf + 4);
    uint32_t ver = rd_le32(buf + 72);
    uint32_t build = rd_le32(buf + 76);
    size_t i;

    if (zero != 0 || magic != IWL_UCODE_TLV_MAGIC)
      return -2;

    local.valid = true;
    local.major = iwl_ucode_major(ver);
    local.minor = iwl_ucode_minor(ver);
    local.api = iwl_ucode_api(ver);
    local.build = build;

    for (i = 0; i < 64; i++) {
      local.human_readable[i] = (char)buf[8 + i];
      if (buf[8 + i] == 0)
        break;
    }
    local.human_readable[64] = '\0';
  }

  offset = sizeof(struct iwl_ucode_tlv_header);
  if (offset > size)
    return -3;

  tlv_end = size;
  while (offset + sizeof(struct iwl_ucode_tlv) <= tlv_end) {
    uint32_t type = rd_le32(buf + offset);
    uint32_t length = rd_le32(buf + offset + 4);
    size_t payload = offset + sizeof(struct iwl_ucode_tlv);
    size_t aligned;

    {
      size_t remaining = tlv_end - payload;
      size_t pad;

      if ((size_t)length > remaining)
        return -4;

      /* TLVs are padded to a multiple of 4 bytes. */
      pad = (4U - ((size_t)length & 3U)) & 3U;
      if (pad > remaining - (size_t)length)
        return -5;
      aligned = (size_t)length + pad;
    }

    local.tlv_count++;
    switch (type) {
    case IWL_UCODE_TLV_INST:
      local.inst_sections++;
      break;
    case IWL_UCODE_TLV_DATA:
      local.data_sections++;
      break;
    case IWL_UCODE_TLV_INIT:
      local.init_sections++;
      break;
    case IWL_UCODE_TLV_INIT_DATA:
      local.init_data_sections++;
      break;
    case IWL_UCODE_TLV_BOOT:
      local.boot_sections++;
      break;
    case IWL_UCODE_TLV_PAGING:
      local.paging_sections++;
      break;
    case IWL_UCODE_TLV_SEC_RT:
      local.sec_rt_sections++;
      local.sec_rt_bytes += length;
      break;
    case IWL_UCODE_TLV_SEC_INIT:
      local.sec_init_sections++;
      local.sec_init_bytes += length;
      break;
    case IWL_UCODE_TLV_SEC_WOWLAN:
      local.sec_wowlan_sections++;
      local.sec_wowlan_bytes += length;
      break;
    case IWL_UCODE_TLV_SEC_RT_USNIFFER:
      local.sec_rtf_sections++;
      local.sec_rtf_bytes += length;
      break;
    case IWL_UCODE_TLV_NUM_OF_CPU:
      if (length >= 4)
        local.num_of_cpu = rd_le32(buf + payload);
      break;
    case IWL_UCODE_TLV_FW_VERSION:
      local.has_fw_version = 1;
      if (length == 12) {
        local.fw_ver_major = rd_le32(buf + payload);
        local.fw_ver_minor = rd_le32(buf + payload + 4);
        local.fw_ver_api = rd_le32(buf + payload + 8);
      }
      break;
    case IWL_UCODE_TLV_PHY_SKU:
      if (length == 4) {
        local.phy_sku = rd_le32(buf + payload);
        local.has_phy_sku = 1;
      }
      break;
    case IWL_UCODE_TLV_INIT_ERRLOG_PTR:
      if (length == 4) {
        local.init_errlog_ptr = rd_le32(buf + payload);
        local.has_init_errlog_ptr = 1;
      }
      break;
    case IWL_UCODE_TLV_RUNT_ERRLOG_PTR:
      if (length == 4) {
        local.runt_errlog_ptr = rd_le32(buf + payload);
        local.has_runt_errlog_ptr = 1;
      }
      break;
    case IWL_UCODE_TLV_INIT_EVTLOG_PTR:
      if (length == 4) {
        local.init_evtlog_ptr = rd_le32(buf + payload);
        local.has_init_evtlog_ptr = 1;
      }
      break;
    case IWL_UCODE_TLV_RUNT_EVTLOG_PTR:
      if (length == 4) {
        local.runt_evtlog_ptr = rd_le32(buf + payload);
        local.has_runt_evtlog_ptr = 1;
      }
      break;
    case IWL_UCODE_TLV_INIT_EVTLOG_SIZE:
      if (length == 4) {
        local.init_evtlog_size = rd_le32(buf + payload);
        local.has_init_evtlog_size = 1;
      }
      break;
    case IWL_UCODE_TLV_RUNT_EVTLOG_SIZE:
      if (length == 4) {
        local.runt_evtlog_size = rd_le32(buf + payload);
        local.has_runt_evtlog_size = 1;
      }
      break;
    default:
      break;
    }

    offset = payload + aligned;
  }

  if (offset != tlv_end) {
    /* Trailing bytes smaller than a TLV header are tolerated only if zero
     * padding; otherwise malformed. */
    size_t rem = tlv_end - offset;
    size_t i;

    if (rem >= sizeof(struct iwl_ucode_tlv))
      return -6;
    for (i = 0; i < rem; i++) {
      if (buf[offset + i] != 0)
        return -6;
    }
  }

  if (out != NULL)
    *out = local;
  return 0;
}

#define IWL8265_STR_(x) #x
#define IWL8265_STR(x) IWL8265_STR_(x)

const char *iwl8265_firmware_default_name(void) {
#ifdef CONFIG_ATTO_IWLWIFI_FIRMWARE_NAME
  return IWL8265_STR(CONFIG_ATTO_IWLWIFI_FIRMWARE_NAME);
#else
  return "iwlwifi-8265-36.ucode";
#endif
}

const char *iwl8265_firmware_default_path(void) {
#ifdef CONFIG_ATTO_IWLWIFI_FIRMWARE_NAME
  return "/lib/firmware/" IWL8265_STR(CONFIG_ATTO_IWLWIFI_FIRMWARE_NAME);
#else
  return "/lib/firmware/iwlwifi-8265-36.ucode";
#endif
}

int iwl_fw_collect_sections(const void *image, size_t size, uint32_t want_type,
                            struct iwl_fw_section_info *out, uint32_t max,
                            uint32_t *count) {
  const uint8_t *buf = (const uint8_t *)image;
  size_t offset;
  uint32_t n = 0;

  if (count != NULL)
    *count = 0;
  if (buf == NULL || size < sizeof(struct iwl_ucode_tlv_header))
    return -1;
  if (rd_le32(buf) != 0 || rd_le32(buf + 4) != IWL_UCODE_TLV_MAGIC)
    return -2;

  offset = sizeof(struct iwl_ucode_tlv_header);
  while (offset + sizeof(struct iwl_ucode_tlv) <= size) {
    uint32_t type = rd_le32(buf + offset);
    uint32_t length = rd_le32(buf + offset + 4);
    size_t payload = offset + sizeof(struct iwl_ucode_tlv);
    size_t remaining;
    size_t pad;
    size_t aligned;

    remaining = size - payload;
    if ((size_t)length > remaining)
      return -4;
    pad = (4U - ((size_t)length & 3U)) & 3U;
    if (pad > remaining - (size_t)length)
      return -5;
    aligned = (size_t)length + pad;

    /* Keep only sections for the requested TLV type (per-type array, as in
     * OpenBSD iwm_firmware_store_section()). Separators (0xFFFFCCCC /
     * 0xAAAABBBB) are stored because they share the same TLV type. */
    if (type == want_type) {
      if (length < 4)
        return -6;
      if (n >= max)
        return -7;
      out[n].type = type;
      out[n].offset = rd_le32(buf + payload);
      out[n].data = buf + payload + 4;
      out[n].len = length - 4;
      n++;
    }

    offset = payload + aligned;
  }

  if (count != NULL)
    *count = n;
  return 0;
}

uint32_t iwl_fw_chunk_count(uint32_t byte_count, uint32_t chunk_max) {
  if (chunk_max == 0)
    return 0;
  if (byte_count == 0)
    return 0;
  return (byte_count + chunk_max - 1U) / chunk_max;
}

bool iwl_fw_section_matches(uint32_t section_type, uint32_t want_type) {
  return section_type == want_type;
}

uint16_t iwl_rx_release_wptr(uint16_t read_idx, uint16_t ring_size) {
  uint16_t w;

  if (ring_size == 0)
    return 0;

  w = (read_idx == 0) ? (uint16_t)(ring_size - 1U) : (uint16_t)(read_idx - 1U);
  return (uint16_t)(w & (uint16_t)~7U);
}

int iwl_rx_parse_packet(const void *buf, uint32_t buf_len,
                        struct iwl_rx_pkt_info *out) {
  const uint8_t *p = (const uint8_t *)buf;
  uint32_t len_n_flags;
  uint32_t len;

  if (out != NULL) {
    out->len = 0;
    out->cmd = 0;
    out->flags = 0;
    out->seq = 0;
    out->payload = NULL;
    out->payload_len = 0;
  }
  if (p == NULL || out == NULL)
    return -1;
  /* len_n_flags (4) + cmd_header (4) */
  if (buf_len < 8)
    return -2;

  len_n_flags = rd_le32(p);
  len = len_n_flags & 0x00003fffU; /* IWM_FH_RSCSR_FRAME_SIZE_MSK */
  if (len < 4)
    return -3;
  if (len > buf_len - 4)
    return -4;

  out->len = len;
  out->cmd = p[4];
  out->flags = p[5];
  out->seq = (uint16_t)((uint16_t)p[6] | ((uint16_t)p[7] << 8));
  out->payload = p + 8;
  out->payload_len = len - 4;
  return 0;
}

int iwl_rx_parse_alive(const void *payload, uint32_t len,
                       struct iwl_alive_info *out) {
  const uint8_t *p = (const uint8_t *)payload;

  if (out != NULL) {
    out->status = 0;
    out->flags = 0;
    out->error_event_table_ptr = 0;
    out->log_event_table_ptr = 0;
    out->scd_base_ptr = 0;
  }
  if (p == NULL || out == NULL)
    return -1;
  /* v1 minimum up to log_event_table_ptr (offset 28 + 4). */
  if (len < 32)
    return -2;

  out->status = (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
  out->flags = (uint16_t)((uint16_t)p[2] | ((uint16_t)p[3] << 8));
  out->error_event_table_ptr = rd_le32(p + 24);
  out->log_event_table_ptr = rd_le32(p + 28);
  /* scd_base_ptr exists in v2/v3 at offset 44; optional. */
  if (len >= 48)
    out->scd_base_ptr = rd_le32(p + 44);
  return 0;
}

/*
 * Reference: OpenBSD if_iwmreg.h / if_iwm.c iwm_nic_config() v1.419.
 * CSR_HW_IF_CONFIG_REG bit layout:
 *   MAC_DASH bits [1:0], MAC_STEP bits [3:2]
 *   PHY_TYPE bits [11:10], PHY_DASH bits [13:12], PHY_STEP bits [15:14]
 *   MAC_SI bit 8, RADIO_SI bit 9 (OpenBSD if_iwmreg.h v1.70)
 * HW_REV: DASH = hw_rev[1:0], STEP = hw_rev[3:2]
 * PHY_SKU: RADIO_TYPE [1:0], RADIO_STEP [3:2], RADIO_DASH [5:4]
 */
#define IWL_HW_IF_MAC_DASH_MSK 0x00000003U
#define IWL_HW_IF_MAC_STEP_MSK 0x0000000CU
#define IWL_HW_IF_MAC_SI_BIT 0x00000100U
#define IWL_HW_IF_RADIO_SI_BIT 0x00000200U
#define IWL_HW_IF_PHY_TYPE_MSK 0x00000C00U
#define IWL_HW_IF_PHY_DASH_MSK 0x00003000U
#define IWL_HW_IF_PHY_STEP_MSK 0x0000C000U

#define IWL_HW_IF_MAC_DASH_POS 0U
#define IWL_HW_IF_MAC_STEP_POS 2U
#define IWL_HW_IF_PHY_TYPE_POS 10U
#define IWL_HW_IF_PHY_DASH_POS 12U
#define IWL_HW_IF_PHY_STEP_POS 14U

#define IWL_HW_REV_DASH(v) (((v) & 0x00000003U) >> 0)
#define IWL_HW_REV_STEP(v) (((v) & 0x0000000CU) >> 2)

#define IWL_PHY_CFG_TYPE(v) (((v) & 0x00000003U) >> 0)
#define IWL_PHY_CFG_STEP(v) (((v) & 0x0000000CU) >> 2)
#define IWL_PHY_CFG_DASH(v) (((v) & 0x00000030U) >> 4)

uint32_t iwl_hw_if_config_mask(void) {
  return IWL_HW_IF_MAC_DASH_MSK | IWL_HW_IF_MAC_STEP_MSK |
         IWL_HW_IF_PHY_TYPE_MSK | IWL_HW_IF_PHY_DASH_MSK |
         IWL_HW_IF_PHY_STEP_MSK | IWL_HW_IF_RADIO_SI_BIT | IWL_HW_IF_MAC_SI_BIT;
}

uint32_t iwl_hw_if_config_value(uint32_t hw_rev, uint32_t phy_sku) {
  uint32_t reg_val = 0;

  reg_val |= (IWL_HW_REV_STEP(hw_rev) << IWL_HW_IF_MAC_STEP_POS) &
             IWL_HW_IF_MAC_STEP_MSK;
  reg_val |= (IWL_HW_REV_DASH(hw_rev) << IWL_HW_IF_MAC_DASH_POS) &
             IWL_HW_IF_MAC_DASH_MSK;
  reg_val |= (IWL_PHY_CFG_TYPE(phy_sku) << IWL_HW_IF_PHY_TYPE_POS) &
             IWL_HW_IF_PHY_TYPE_MSK;
  reg_val |= (IWL_PHY_CFG_STEP(phy_sku) << IWL_HW_IF_PHY_STEP_POS) &
             IWL_HW_IF_PHY_STEP_MSK;
  reg_val |= (IWL_PHY_CFG_DASH(phy_sku) << IWL_HW_IF_PHY_DASH_POS) &
             IWL_HW_IF_PHY_DASH_MSK;
  return reg_val;
}

enum iwl_fw_section_action iwl_fw_classify_cpu_section(uint32_t offset,
                                                       uint32_t type,
                                                       uint32_t want_type,
                                                       bool has_data) {
  if (offset == IWL_FW_CPU1_CPU2_SEPARATOR)
    return IWL_FW_SECTION_STOP_CPU1_CPU2;
  if (offset == IWL_FW_PAGING_SEPARATOR)
    return IWL_FW_SECTION_STOP_PAGING;
  if (!iwl_fw_section_matches(type, want_type))
    return IWL_FW_SECTION_SKIP;
  if (!has_data)
    return IWL_FW_SECTION_STOP_NULL;
  return IWL_FW_SECTION_LOAD;
}

int iwl_fw_first_diff(const uint8_t *a, const uint8_t *b, uint32_t n) {
  uint32_t i;

  if (a == NULL || b == NULL)
    return (n == 0) ? -1 : 0;
  for (i = 0; i < n; i++) {
    if (a[i] != b[i])
      return (int)i;
  }
  return -1;
}
