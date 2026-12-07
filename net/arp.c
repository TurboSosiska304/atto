/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/net.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARP_ENTRIES 16
#define ARP_PACKET_SIZE 28

struct arp_entry {
  uint32_t address;
  uint8_t mac[NET_MAC_SIZE];
  bool valid;
};

static struct arp_entry entries[ARP_ENTRIES];
static uint32_t next_entry;

void net_arp_init(void) {
  memset(entries, 0, sizeof(entries));
  next_entry = 0;
}

static struct arp_entry *entry_for(uint32_t address) {
  uint32_t index;

  for (index = 0; index < ARP_ENTRIES; index++) {
    if (entries[index].valid && entries[index].address == address)
      return &entries[index];
  }

  for (index = 0; index < ARP_ENTRIES; index++) {
    if (!entries[index].valid)
      return &entries[index];
  }

  index = next_entry;
  next_entry = (next_entry + 1U) % ARP_ENTRIES;
  return &entries[index];
}

static void send_arp(struct net_device *device, uint16_t operation,
                     const uint8_t ethernet_destination[NET_MAC_SIZE],
                     const uint8_t target_mac[NET_MAC_SIZE],
                     uint32_t target_address) {
  uint8_t frame[NET_ETHERNET_HEADER + ARP_PACKET_SIZE];
  uint8_t *arp = frame + NET_ETHERNET_HEADER;
  uint32_t source_address = device->ipv4;

  memset(frame, 0, sizeof(frame));
  memcpy(frame, ethernet_destination, NET_MAC_SIZE);
  memcpy(frame + 6, device->mac, NET_MAC_SIZE);
  net_write_be16(frame + 12, NET_ETHERTYPE_ARP);

  net_write_be16(arp + 0, 1);
  net_write_be16(arp + 2, NET_ETHERTYPE_IPV4);
  arp[4] = NET_MAC_SIZE;
  arp[5] = 4;
  net_write_be16(arp + 6, operation);
  memcpy(arp + 8, device->mac, NET_MAC_SIZE);
  memcpy(arp + 14, &source_address, 4);
  memcpy(arp + 18, target_mac, NET_MAC_SIZE);
  memcpy(arp + 24, &target_address, 4);

  (void)device->ops->transmit(device, frame, sizeof(frame));
}

void net_arp_request(struct net_device *device, uint32_t address) {
  static const uint8_t broadcast[NET_MAC_SIZE] = {0xff, 0xff, 0xff,
                                                  0xff, 0xff, 0xff};
  static const uint8_t zero[NET_MAC_SIZE] = {0, 0, 0, 0, 0, 0};

  if (device == NULL || device->ops == NULL)
    return;
  send_arp(device, 1, broadcast, zero, address);
}

bool net_arp_resolve(struct net_device *device, uint32_t address,
                     uint8_t mac[NET_MAC_SIZE]) {
  uint32_t index;

  (void)device;

  for (index = 0; index < ARP_ENTRIES; index++) {
    if (entries[index].valid && entries[index].address == address) {
      memcpy(mac, entries[index].mac, NET_MAC_SIZE);
      return true;
    }
  }

  return false;
}

void net_arp_input(struct net_device *device, const uint8_t *packet,
                   size_t length) {
  uint16_t operation;
  uint32_t source_address;
  uint32_t target_address;
  const uint8_t *source_mac;

  if (device == NULL || packet == NULL || length < ARP_PACKET_SIZE)
    return;
  if (net_read_be16(packet + 0) != 1)
    return;
  if (net_read_be16(packet + 2) != NET_ETHERTYPE_IPV4)
    return;
  if (packet[4] != NET_MAC_SIZE || packet[5] != 4)
    return;

  operation = net_read_be16(packet + 6);
  source_mac = packet + 8;
  memcpy(&source_address, packet + 14, 4);
  memcpy(&target_address, packet + 24, 4);

  if (operation == 1 && target_address == device->ipv4) {
    send_arp(device, 2, source_mac, source_mac, source_address);
    return;
  }

  if (operation == 2) {
    struct arp_entry *entry = entry_for(source_address);

    entry->address = source_address;
    memcpy(entry->mac, source_mac, NET_MAC_SIZE);
    entry->valid = true;
  }
}
