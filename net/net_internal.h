/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/net.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void net_loopback_init(void);
struct net_device *net_loopback_device(void);

void net_arp_init(void);
void net_arp_input(struct net_device *device, const uint8_t *packet,
                   size_t length);
bool net_arp_resolve(struct net_device *device, uint32_t address,
                     uint8_t mac[NET_MAC_SIZE]);
void net_arp_request(struct net_device *device, uint32_t address);

void net_ipv4_input(struct net_device *device, const uint8_t *packet,
                    size_t length);
uint16_t net_checksum(const void *data, size_t length);

void net_icmp_input(uint32_t source, uint32_t destination,
                    const uint8_t *packet, size_t length);
int net_icmp_send(uint32_t destination, const void *data, size_t length,
                  uint16_t identifier, uint16_t sequence);

void net_udp_input(uint32_t source, uint32_t destination, const uint8_t *packet,
                   size_t length);
int net_udp_send(uint32_t source_address, uint32_t destination,
                 uint16_t source_port, uint16_t destination_port,
                 const void *data, size_t length);
int net_udp_send_from(uint32_t source_address, uint32_t destination,
                      uint16_t source_port, uint16_t destination_port,
                      const void *data, size_t length);
int net_send_ipv4_from(struct net_device *device, uint32_t source,
                       uint32_t destination,
                       const uint8_t dest_mac[NET_MAC_SIZE], uint8_t protocol,
                       const void *payload, size_t length);

void net_icmp_receive(uint32_t source, const uint8_t *packet, size_t length);
void net_udp_receive(uint32_t source, uint32_t destination,
                     uint16_t source_port, uint16_t destination_port,
                     const uint8_t *data, size_t length);

uint16_t net_read_be16(const uint8_t *data);
uint32_t net_read_be32(const uint8_t *data);
void net_write_be16(uint8_t *data, uint16_t value);
void net_write_be32(uint8_t *data, uint32_t value);
