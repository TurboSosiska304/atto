/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_CDC_CLASS_COMM 0x02U
#define USB_CDC_SUBCLASS_ACM 0x02U
#define USB_CDC_SUBCLASS_ECM 0x06U
#define USB_CDC_SUBCLASS_NCM 0x0dU
#define USB_CDC_PROTO_NONE 0x00U
#define USB_CDC_PROTO_RNDIS 0xffU
#define USB_CDC_CLASS_DATA 0x0aU

#define USB_CDC_CS_INTERFACE 0x24U
#define USB_CDC_SUBTYPE_ETHERNET 0x0fU
#define USB_CDC_SUBTYPE_NCM 0x1aU

#define USB_CDC_REQ_SET_ETHERNET_PACKET_FILTER 0x43U
#define USB_CDC_REQ_SET_NTB_INPUT_SIZE 0x86U
#define USB_CDC_REQ_GET_NTB_PARAMETERS 0x80U

#define USB_CDC_PACKET_TYPE_DIRECTED (1U << 0)
#define USB_CDC_PACKET_TYPE_MULTICAST (1U << 4)
#define USB_CDC_PACKET_TYPE_BROADCAST (1U << 3)
#define USB_CDC_PACKET_TYPE_PROMISCUOUS (1U << 5)

#define USB_CDC_NTH16_SIGNATURE 0x484d434eU /* "NCMH" */
#define USB_CDC_NDP16_SIGNATURE 0x304d434eU /* "NCM0" */

#define USB_CDC_NTH16_LEN 12U
#define USB_CDC_NDP16_ENTRY_LEN 4U
#define USB_CDC_NDP16_HEADER_LEN 8U
#define USB_CDC_MAX_NTB 16384U

enum usb_cdc_kind {
  USB_CDC_KIND_NONE = 0,
  USB_CDC_KIND_ECM,
  USB_CDC_KIND_NCM,
  USB_CDC_KIND_RNDIS,
};

struct usb_cdc_ep {
  uint8_t address;
  uint16_t max_packet;
  uint8_t interval;
};

struct usb_cdc_info {
  enum usb_cdc_kind kind;
  uint8_t config_value;
  uint8_t comm_interface;
  uint8_t data_interface;
  bool has_data_interface;
  uint8_t data_alt_setting;
  uint8_t mac_string_index;
  struct usb_cdc_ep bulk_in;
  struct usb_cdc_ep bulk_out;
  struct usb_cdc_ep intr_in;
  bool has_intr_in;
  uint16_t max_segment_size;
  uint16_t ntb_in_max_size;
  uint16_t ntb_out_max_size;
  uint16_t ndp_out_divisor;
  uint16_t ndp_out_payload_remainder;
  uint16_t ndp_out_alignment;
  uint16_t ntb_out_max_datagrams;
};

bool usb_cdc_parse_config(const uint8_t *buf, uint16_t len,
                          struct usb_cdc_info *info);

bool usb_cdc_parse_mac_string(const uint8_t *desc, uint16_t len,
                              uint8_t mac[6]);

uint16_t usb_cdc_ncm_build_ntb16(uint8_t *out, uint16_t out_size,
                                 uint16_t ndp_alignment, uint16_t ndp_divisor,
                                 uint16_t ndp_remainder,
                                 const uint8_t *const *frames,
                                 const uint16_t *lengths, uint16_t count,
                                 uint16_t next_sequence);

/*
 * Parse one NTH16+NDP16 NTB. Returns the number of datagrams found (up to
 * max_datagrams). out_offsets/out_lengths point into the original ntb buffer.
 */
uint16_t usb_cdc_ncm_parse_ntb16(const uint8_t *ntb, uint16_t len,
                                 uint16_t *out_offsets, uint16_t *out_lengths,
                                 uint16_t max_datagrams);
