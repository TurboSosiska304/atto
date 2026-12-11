/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#ifndef ATTO_IWL8265_FW_H
#define ATTO_IWL8265_FW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Intel iwlwifi TLV ucode image parser.
 *
 * This is a pure parser for offline validation and for the kernel driver.
 * It does not allocate memory and does not touch hardware.
 */

#define IWL_UCODE_TLV_MAGIC 0x0a4c5749U

/* TLV types we care about for stage A. */
#define IWL_UCODE_TLV_INST 1U
#define IWL_UCODE_TLV_DATA 2U
#define IWL_UCODE_TLV_INIT 3U
#define IWL_UCODE_TLV_INIT_DATA 4U
#define IWL_UCODE_TLV_BOOT 5U
#define IWL_UCODE_TLV_PROBE_MAX_LEN 6U
#define IWL_UCODE_TLV_PAGING 32U
#define IWL_UCODE_TLV_NUM_OF_CPU 27U
#define IWL_UCODE_TLV_FW_VERSION 36U
#define IWL_UCODE_TLV_PHY_SKU 23U
/* Error/event log pointers (SRAM addresses). */
#define IWL_UCODE_TLV_RUNT_ERRLOG_PTR 10U
#define IWL_UCODE_TLV_INIT_ERRLOG_PTR 13U
#define IWL_UCODE_TLV_RUNT_EVTLOG_PTR 8U
#define IWL_UCODE_TLV_INIT_EVTLOG_PTR 11U
#define IWL_UCODE_TLV_RUNT_EVTLOG_SIZE 9U
#define IWL_UCODE_TLV_INIT_EVTLOG_SIZE 12U
#define IWL_UCODE_TLV_SEC_RT 19U
#define IWL_UCODE_TLV_SEC_INIT 20U
#define IWL_UCODE_TLV_SEC_WOWLAN 21U
#define IWL_UCODE_TLV_SEC_RT_USNIFFER 34U

struct iwl_ucode_tlv_header {
  uint32_t zero;
  uint32_t magic;
  uint8_t human_readable[64];
  uint32_t ver;
  uint32_t build;
  uint64_t ignore;
};

struct iwl_ucode_tlv {
  uint32_t type;
  uint32_t length;
};

struct iwl_fw_summary {
  bool valid;
  uint32_t major;
  uint32_t minor;
  uint32_t api;
  uint32_t build;
  uint32_t tlv_count;
  uint32_t inst_sections;
  uint32_t data_sections;
  uint32_t init_sections;
  uint32_t init_data_sections;
  uint32_t boot_sections;
  uint32_t paging_sections;
  uint32_t sec_rt_sections;
  uint32_t sec_init_sections;
  uint32_t sec_wowlan_sections;
  uint32_t sec_rtf_sections;
  uint32_t sec_rt_bytes;
  uint32_t sec_init_bytes;
  uint32_t sec_wowlan_bytes;
  uint32_t sec_rtf_bytes;
  uint32_t num_of_cpu;
  uint8_t has_fw_version;
  uint32_t fw_ver_major;
  uint32_t fw_ver_minor;
  uint32_t fw_ver_api;
  uint32_t phy_sku;
  uint8_t has_phy_sku;
  uint32_t init_errlog_ptr;
  uint32_t init_evtlog_ptr;
  uint32_t init_evtlog_size;
  uint32_t runt_errlog_ptr;
  uint32_t runt_evtlog_ptr;
  uint32_t runt_evtlog_size;
  uint8_t has_init_errlog_ptr;
  uint8_t has_init_evtlog_ptr;
  uint8_t has_init_evtlog_size;
  uint8_t has_runt_errlog_ptr;
  uint8_t has_runt_evtlog_ptr;
  uint8_t has_runt_evtlog_size;
  char human_readable[65];
};

/*
 * Parse an iwlwifi TLV ucode image.
 *
 * \param data firmware image bytes
 * \param size image size in bytes
 * \param out summary output (may be NULL)
 *
 * \returns 0 on success, negative on malformed image
 */
int iwl_fw_parse(const void *data, size_t size, struct iwl_fw_summary *out);

/* Extract version components from TLV header ver field. */
static inline uint32_t iwl_ucode_major(uint32_t ver) {
  return (ver >> 24) & 0xffU;
}

static inline uint32_t iwl_ucode_minor(uint32_t ver) {
  return (ver >> 12) & 0xfffU;
}

static inline uint32_t iwl_ucode_api(uint32_t ver) {
  return ver & 0xfffU;
}

static inline uint32_t iwl_ucode_serial(uint32_t ver) {
  return (ver >> 0) &
         0xfffU; /* same low bits; serial not encoded same as api */
}

struct iwl_fw_section_info {
  uint32_t type;
  uint32_t offset;
  uint32_t len;
  const uint8_t *data;
};

int iwl_fw_collect_sections(const void *image, size_t size, uint32_t want_type,
                            struct iwl_fw_section_info *out, uint32_t max,
                            uint32_t *count);

/*
 * Return true when a collected firmware section belongs to the image type
 * being loaded. Reference (OpenBSD iwm.c v1.419): INIT alive uses
 * IWM_UCODE_TLV_SEC_INIT / IWM_UCODE_TYPE_INIT; REGULAR is loaded after
 * alive/post_alive and after a device stop/restart (next stage).
 */
bool iwl_fw_section_matches(uint32_t section_type, uint32_t want_type);

#define IWL_FW_CPU1_CPU2_SEPARATOR 0xFFFFCCCCU
#define IWL_FW_PAGING_SEPARATOR 0xAAAABBBBU

enum iwl_fw_section_action {
  IWL_FW_SECTION_LOAD = 0,
  IWL_FW_SECTION_SKIP = 1,
  IWL_FW_SECTION_STOP_CPU1_CPU2 = 2,
  IWL_FW_SECTION_STOP_PAGING = 3,
  IWL_FW_SECTION_STOP_NULL = 4,
};

/*
 * Classify a firmware section for the 8000-family CPU loader.
 *
 * Separators are checked before type filtering, matching OpenBSD
 * iwm_load_cpu_sections_8000() (if_iwm.c v1.419).
 */
enum iwl_fw_section_action iwl_fw_classify_cpu_section(uint32_t offset,
                                                       uint32_t type,
                                                       uint32_t want_type,
                                                       bool has_data);

/*
 * Returns index of first differing byte, or -1 if equal for n bytes.
 */
int iwl_fw_first_diff(const uint8_t *a, const uint8_t *b, uint32_t n);

/* Return number of DMA chunks needed for a byte count (pure/testable). */
uint32_t iwl_fw_chunk_count(uint32_t byte_count, uint32_t chunk_max);

/*
 * Compute FH_RSCSR_CHNL0_WPTR value after consuming RX descriptors.
 *
 * Reference semantics (OpenBSD iwm_notif_intr / 8000 RX):
 * write (hw-1) & ~7, where hw is the next descriptor index to be read by
 * software (descriptor units, 8-aligned). Returns 0 when ring_size is 0.
 */
uint16_t iwl_rx_release_wptr(uint16_t read_idx, uint16_t ring_size);

/*
 * Compute CSR_HW_IF_CONFIG_REG value for 8000-family nic_config.
 * Reference: OpenBSD iwm_nic_config() (if_iwm.c v1.419).
 */
uint32_t iwl_hw_if_config_value(uint32_t hw_rev, uint32_t phy_sku);
uint32_t iwl_hw_if_config_mask(void);

struct iwl_rx_pkt_info {
  uint32_t len;
  uint8_t cmd;
  uint8_t flags;
  uint16_t seq;
  const uint8_t *payload;
  uint32_t payload_len;
};

/*
 * Parse a legacy RX packet buffer (len_n_flags + cmd_header + payload).
 * Returns 0 on success, negative on malformed/truncated input.
 */
int iwl_rx_parse_packet(const void *buf, uint32_t buf_len,
                        struct iwl_rx_pkt_info *out);

struct iwl_alive_info {
  uint16_t status;
  uint16_t flags;
  uint32_t error_event_table_ptr;
  uint32_t log_event_table_ptr;
  uint32_t scd_base_ptr;
};

/* Parse ALIVE response payload (v1/v2/v3-compatible prefix). */
int iwl_rx_parse_alive(const void *payload, uint32_t len,
                       struct iwl_alive_info *out);

/* Firmware path helper (pure/testable). */
const char *iwl8265_firmware_default_name(void);
const char *iwl8265_firmware_default_path(void);

#endif