/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/net.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_LOCAL_QUEUE 8

struct net_local_packet {
  struct net_device *device;
  size_t length;
  uint8_t data[NET_MAX_FRAME];
};

static uint16_t next_identifier;
static struct net_local_packet local_queue[NET_LOCAL_QUEUE];
static unsigned int local_head;
static unsigned int local_tail;
static unsigned int local_count;

static int net_local_enqueue(struct net_device *device, const void *packet,
                             size_t length) {
  struct net_local_packet *entry;

  if (length > NET_MAX_FRAME)
    return -EMSGSIZE;
  if (local_count >= NET_LOCAL_QUEUE)
    return -EAGAIN;

  entry = &local_queue[local_tail];
  entry->device = device;
  entry->length = length;
  memcpy(entry->data, packet, length);
  local_tail = (local_tail + 1U) % NET_LOCAL_QUEUE;
  local_count++;
  return 0;
}

/* Deliver locally generated packets from the poll loop, not from the send
 * path. Delivering TCP segments synchronously recurses through ACK
 * generation on loopback and can overflow the kernel stack. */
void net_ipv4_poll(void) {
  unsigned int budget = NET_LOCAL_QUEUE * 4U;

  while (local_count != 0 && budget-- != 0U) {
    struct net_local_packet *entry = &local_queue[local_head];

    net_ipv4_input(entry->device, entry->data, entry->length);
    local_head = (local_head + 1U) % NET_LOCAL_QUEUE;
    local_count--;
  }
}

uint16_t net_checksum(const void *data, size_t length) {
  const uint8_t *bytes = data;
  uint32_t sum = 0;
  size_t index;

  for (index = 0; index + 1 < length; index += 2)
    sum += ((uint16_t)bytes[index] << 8) | bytes[index + 1];
  if (index < length)
    sum += (uint16_t)bytes[index] << 8;

  while ((sum >> 16) != 0)
    sum = (sum & 0xffffU) + (sum >> 16);

  return (uint16_t)~sum;
}

static void build_ipv4(uint8_t *packet, uint32_t source, uint32_t destination,
                       uint8_t protocol, const void *payload, size_t length) {
  memset(packet, 0, NET_IPV4_HEADER);
  packet[0] = 0x45;
  net_write_be16(packet + 2, (uint16_t)(NET_IPV4_HEADER + length));
  net_write_be16(packet + 4, next_identifier++);
  packet[8] = 64;
  packet[9] = protocol;
  memcpy(packet + 12, &source, 4);
  memcpy(packet + 16, &destination, 4);
  memcpy(packet + NET_IPV4_HEADER, payload, length);
  net_write_be16(packet + 10, net_checksum(packet, NET_IPV4_HEADER));
}

int net_send_ipv4_from(struct net_device *device, uint32_t source,
                       uint32_t destination,
                       const uint8_t dest_mac[NET_MAC_SIZE], uint8_t protocol,
                       const void *payload, size_t length) {
  uint8_t packet[NET_MAX_FRAME];
  uint8_t frame[NET_MAX_FRAME];
  uint8_t next_mac[NET_MAC_SIZE];
  uint32_t next_hop;
  size_t total;
  int result;

  if (device == NULL || !device->up || device->ops == NULL)
    return -ENETUNREACH;
  if (length > NET_MAX_PAYLOAD)
    return -EMSGSIZE;

  total = NET_IPV4_HEADER + length;
  build_ipv4(packet, source, destination, protocol, payload, length);

  if (dest_mac != NULL) {
    memcpy(next_mac, dest_mac, NET_MAC_SIZE);
  } else {
    if ((destination & device->netmask) == (source & device->netmask))
      next_hop = destination;
    else
      next_hop = device->gateway;

    if (next_hop == 0)
      return -ENETUNREACH;
    if (!net_arp_resolve(device, next_hop, next_mac)) {
      net_arp_request(device, next_hop);
      return -EAGAIN;
    }
  }

  memcpy(frame, next_mac, NET_MAC_SIZE);
  memcpy(frame + 6, device->mac, NET_MAC_SIZE);
  net_write_be16(frame + 12, NET_ETHERTYPE_IPV4);
  memcpy(frame + NET_ETHERNET_HEADER, packet, total);

  result = device->ops->transmit(device, frame, NET_ETHERNET_HEADER + total);
  if (result < 0)
    return result;
  return 0;
}

int net_send_ipv4(uint32_t destination, uint8_t protocol, const void *payload,
                  size_t length) {
  struct net_device *device;
  uint8_t packet[NET_MAX_FRAME];
  size_t total;

  if (length > NET_MAX_PAYLOAD)
    return -EMSGSIZE;

  total = NET_IPV4_HEADER + length;

  if ((destination & NET_IPV4(255, 0, 0, 0)) == NET_IPV4(127, 0, 0, 0)) {
    device = net_loopback_device();
    build_ipv4(packet, device->ipv4, destination, protocol, payload, length);
    return net_local_enqueue(device, packet, total);
  }

  device = net_default();
  if (device == NULL || !device->up || device->ipv4 == 0)
    return -ENETUNREACH;

  if (destination == device->ipv4) {
    build_ipv4(packet, device->ipv4, destination, protocol, payload, length);
    return net_local_enqueue(device, packet, total);
  }

  return net_send_ipv4_from(device, device->ipv4, destination, NULL, protocol,
                            payload, length);
}

void net_ipv4_input(struct net_device *device, const uint8_t *packet,
                    size_t length) {
  uint16_t total;
  uint32_t source;
  uint32_t destination;
  uint8_t protocol;
  size_t payload_length;

  if (device == NULL || packet == NULL || length < NET_IPV4_HEADER)
    return;
  if ((packet[0] >> 4) != 4 || (packet[0] & 0x0fU) != 5)
    return;

  total = net_read_be16(packet + 2);
  if (total < NET_IPV4_HEADER || total > length)
    return;
  if (net_checksum(packet, NET_IPV4_HEADER) != 0)
    return;

  memcpy(&source, packet + 12, 4);
  memcpy(&destination, packet + 16, 4);
  if (device->ipv4 != 0 && destination != device->ipv4 &&
      destination != NET_IPV4(255, 255, 255, 255))
    return;

  protocol = packet[9];
  payload_length = total - NET_IPV4_HEADER;

  if (protocol == NET_IPPROTO_ICMP)
    net_icmp_input(source, destination, packet + NET_IPV4_HEADER,
                   payload_length);
  else if (protocol == NET_IPPROTO_TCP)
    net_tcp_input(source, destination, packet + NET_IPV4_HEADER,
                  payload_length);
  else if (protocol == NET_IPPROTO_UDP)
    net_udp_input(source, destination, packet + NET_IPV4_HEADER,
                  payload_length);
}
