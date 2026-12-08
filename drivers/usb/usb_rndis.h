/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_RNDIS_MSG_PACKET 0x00000001U
#define USB_RNDIS_MSG_INITIALIZE 0x00000002U
#define USB_RNDIS_MSG_QUERY 0x00000004U
#define USB_RNDIS_MSG_SET 0x00000005U
#define USB_RNDIS_MSG_KEEPALIVE 0x00000008U

#define USB_RNDIS_MSG_INITIALIZE_CMPLT 0x80000002U
#define USB_RNDIS_MSG_QUERY_CMPLT 0x80000004U
#define USB_RNDIS_MSG_SET_CMPLT 0x80000005U
#define USB_RNDIS_MSG_KEEPALIVE_CMPLT 0x80000008U

#define USB_RNDIS_STATUS_SUCCESS 0x00000000U

#define USB_RNDIS_OID_GEN_SUPPORTED_LIST 0x00010101U
#define USB_RNDIS_OID_GEN_HARDWARE_STATUS 0x00010102U
#define USB_RNDIS_OID_GEN_MAXIMUM_FRAME_SIZE 0x00010106U
#define USB_RNDIS_OID_GEN_LINK_SPEED 0x00010107U
#define USB_RNDIS_OID_GEN_MEDIA_CONNECT_STATUS 0x00010114U
#define USB_RNDIS_OID_GEN_CURRENT_PACKET_FILTER 0x0001010EU
#define USB_RNDIS_OID_802_3_PERMANENT_ADDRESS 0x01010101U
#define USB_RNDIS_OID_802_3_CURRENT_ADDRESS 0x01010102U

#define USB_RNDIS_PACKET_FILTER_DIRECTED 0x00000001U
#define USB_RNDIS_PACKET_FILTER_MULTICAST 0x00000002U
#define USB_RNDIS_PACKET_FILTER_BROADCAST 0x00000008U

#define USB_RNDIS_SEND_ENCAPSULATED 0x00U
#define USB_RNDIS_GET_ENCAPSULATED 0x01U

#define USB_RNDIS_CONTROL_MAX 1024U
#define USB_RNDIS_MAX_TRANSFER 16384U

uint32_t usb_rndis_build_initialize(uint8_t *buf, uint32_t buf_len,
                                    uint32_t request_id, uint32_t max_transfer);

bool usb_rndis_parse_initialize_cmplt(const uint8_t *buf, uint32_t len,
                                      uint32_t request_id,
                                      uint32_t *max_transfer);

uint32_t usb_rndis_build_query(uint8_t *buf, uint32_t buf_len,
                               uint32_t request_id, uint32_t oid,
                               const void *data, uint32_t data_len);

bool usb_rndis_parse_query_cmplt(const uint8_t *buf, uint32_t len,
                                 uint32_t request_id, void *out,
                                 uint32_t out_len, uint32_t *out_len_actual);

uint32_t usb_rndis_build_set(uint8_t *buf, uint32_t buf_len,
                             uint32_t request_id, uint32_t oid,
                             const void *data, uint32_t data_len);

bool usb_rndis_parse_set_cmplt(const uint8_t *buf, uint32_t len,
                               uint32_t request_id);

uint32_t usb_rndis_build_keepalive(uint8_t *buf, uint32_t buf_len,
                                   uint32_t request_id);

bool usb_rndis_parse_keepalive_cmplt(const uint8_t *buf, uint32_t len,
                                     uint32_t request_id);

uint32_t usb_rndis_build_packet(uint8_t *buf, uint32_t buf_len,
                                const uint8_t *frame, uint32_t frame_len);

bool usb_rndis_parse_packet(const uint8_t *buf, uint32_t len,
                            const uint8_t **frame, uint32_t *frame_len);
