/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/lapic.h>
#include <atto/net.h>
#include <atto/printk.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ND_ENTRIES 16
#define ND_OPT_SOURCE_LL 1
#define ND_OPT_TARGET_LL 2
#define ND_OPT_PREFIX 3
#define ND_OPT_RDNSS 25
#define ND_MAX_RETRIES 3
#define ND_RETRY_TICKS 100
#define ND_REACHABLE_TICKS 30000

struct nd_entry {
  struct net_ipv6 address;
  uint8_t mac[NET_MAC_SIZE];
  bool valid;
  bool reachable;
  uint8_t retries;
  uint32_t last_tick;
};

static struct nd_entry entries[ND_ENTRIES];
static uint32_t next_entry;

void net_nd_init(void) {
  memset(entries, 0, sizeof(entries));
  next_entry = 0;
}

static struct nd_entry *entry_for(const struct net_ipv6 *address) {
  uint32_t index;

  for (index = 0; index < ND_ENTRIES; index++) {
    if (entries[index].valid &&
        net_ipv6_equal(&entries[index].address, address))
      return &entries[index];
  }
  for (index = 0; index < ND_ENTRIES; index++) {
    if (!entries[index].valid)
      return &entries[index];
  }
  index = next_entry;
  next_entry = (next_entry + 1U) % ND_ENTRIES;
  return &entries[index];
}

bool net_nd_resolve(struct net_device *device, const struct net_ipv6 *address,
                    uint8_t mac[NET_MAC_SIZE]) {
  uint32_t index;

  (void)device;

  for (index = 0; index < ND_ENTRIES; index++) {
    if (entries[index].valid && entries[index].reachable &&
        net_ipv6_equal(&entries[index].address, address)) {
      memcpy(mac, entries[index].mac, NET_MAC_SIZE);
      return true;
    }
  }
  return false;
}

static void learn(const struct net_ipv6 *address,
                  const uint8_t mac[NET_MAC_SIZE]) {
  struct nd_entry *entry = entry_for(address);

  entry->address = *address;
  memcpy(entry->mac, mac, NET_MAC_SIZE);
  entry->valid = true;
  entry->reachable = true;
  entry->retries = 0;
  entry->last_tick = (uint32_t)lapic_timer_ticks();
}

static void nd_send_ns(struct net_device *device,
                       const struct net_ipv6 *address) {
  uint8_t packet[32];
  struct net_ipv6 source;
  struct net_ipv6 destination;

  net_ipv6_solicited_node(address, &destination);
  source = device->ipv6_link_local;

  memset(packet, 0, sizeof(packet));
  packet[0] = 135; /* Neighbor Solicitation */
  packet[1] = 0;
  memcpy(packet + 8, address->bytes, 16);
  packet[24] = ND_OPT_SOURCE_LL;
  packet[25] = 1; /* 8 bytes */
  memcpy(packet + 26, device->mac, NET_MAC_SIZE);

  net_write_be16(packet + 2, 0);
  net_write_be16(packet + 2, net_ipv6_upper_checksum(&source, &destination,
                                                     NET_IPPROTO_ICMPV6, packet,
                                                     sizeof(packet)));

  (void)net_send_ipv6_from(device, &source, &destination, NET_IPPROTO_ICMPV6,
                           packet, sizeof(packet));
}

void net_nd_request(struct net_device *device, const struct net_ipv6 *address) {
  struct nd_entry *entry;
  uint32_t now;

  if (device == NULL || address == NULL || !device->ipv6_enabled)
    return;

  now = (uint32_t)lapic_timer_ticks();
  entry = entry_for(address);
  if (!entry->valid || !net_ipv6_equal(&entry->address, address)) {
    memset(entry, 0, sizeof(*entry));
    entry->address = *address;
    entry->valid = true;
    entry->reachable = false;
    entry->retries = 0;
    entry->last_tick = now;
  } else if (entry->reachable) {
    return;
  } else {
    if ((uint32_t)(now - entry->last_tick) < ND_RETRY_TICKS)
      return;
  }

  if (entry->retries >= ND_MAX_RETRIES) {
    entry->valid = false;
    return;
  }

  entry->retries++;
  entry->last_tick = now;
  nd_send_ns(device, address);
}

void net_nd_tick(void) {
  uint32_t now = (uint32_t)lapic_timer_ticks();
  uint32_t index;
  struct net_device *device = net_default();

  if (device == NULL || !device->ipv6_enabled)
    return;

  for (index = 0; index < ND_ENTRIES; index++) {
    struct nd_entry *entry = &entries[index];

    if (!entry->valid)
      continue;
    if (!entry->reachable) {
      if (entry->retries >= ND_MAX_RETRIES) {
        entry->valid = false;
        continue;
      }
      if ((uint32_t)(now - entry->last_tick) >= ND_RETRY_TICKS) {
        entry->retries++;
        entry->last_tick = now;
        nd_send_ns(device, &entry->address);
      }
    } else {
      if ((uint32_t)(now - entry->last_tick) >= ND_REACHABLE_TICKS) {
        entry->reachable = false;
        entry->retries = 0;
        entry->last_tick = now;
      }
    }
  }
}

void net_nd_send_rs(struct net_device *device) {
  uint8_t packet[16];
  struct net_ipv6 source;
  struct net_ipv6 destination;

  if (device == NULL || !device->ipv6_enabled)
    return;

  source = device->ipv6_link_local;
  memset(destination.bytes, 0, 16);
  destination.bytes[0] = 0xff;
  destination.bytes[1] = 0x02;
  destination.bytes[15] = 0x02; /* all-routers */

  memset(packet, 0, sizeof(packet));
  packet[0] = 133; /* Router Solicitation */
  packet[1] = 0;
  packet[8] = ND_OPT_SOURCE_LL;
  packet[9] = 1;
  memcpy(packet + 10, device->mac, NET_MAC_SIZE);

  net_write_be16(packet + 2, 0);
  net_write_be16(packet + 2, net_ipv6_upper_checksum(&source, &destination,
                                                     NET_IPPROTO_ICMPV6, packet,
                                                     sizeof(packet)));
  (void)net_send_ipv6_from(device, &source, &destination, NET_IPPROTO_ICMPV6,
                           packet, sizeof(packet));
}

static const uint8_t *find_option(const uint8_t *options, size_t length,
                                  uint8_t type) {
  size_t offset = 0;

  while (offset + 2 <= length) {
    uint8_t option_type = options[offset];
    uint8_t option_len = options[offset + 1];
    size_t bytes;

    if (option_len == 0)
      return NULL;
    bytes = (size_t)option_len * 8U;
    if (offset + bytes > length)
      return NULL;
    if (option_type == type)
      return options + offset;
    offset += bytes;
  }

  return NULL;
}

static void send_na(struct net_device *device, const struct net_ipv6 *target,
                    const struct net_ipv6 *destination, bool solicited) {
  uint8_t packet[32];
  struct net_ipv6 source = *target;

  memset(packet, 0, sizeof(packet));
  packet[0] = 136; /* Neighbor Advertisement */
  packet[1] = 0;
  /* flags: solicited + override */
  packet[4] = (uint8_t)((solicited ? 0x40U : 0x00U) | 0x20U);
  memcpy(packet + 8, target->bytes, 16);
  packet[24] = ND_OPT_TARGET_LL;
  packet[25] = 1;
  memcpy(packet + 26, device->mac, NET_MAC_SIZE);

  net_write_be16(packet + 2, 0);
  net_write_be16(packet + 2, net_ipv6_upper_checksum(&source, destination,
                                                     NET_IPPROTO_ICMPV6, packet,
                                                     sizeof(packet)));

  (void)net_send_ipv6_from(device, &source, destination, NET_IPPROTO_ICMPV6,
                           packet, sizeof(packet));
}

int net_inject_ra_packet(const uint8_t *packet, size_t length) {
  struct net_device *device = net_default();
  struct net_ipv6 source;

  if (device == NULL)
    return -ENODEV;
  memset(source.bytes, 0, 16);
  source.bytes[0] = 0xfe;
  source.bytes[1] = 0x80;
  source.bytes[15] = 0x01;
  net_nd_handle_ra(device, &source, packet, length);
  return 0;
}

void net_nd_handle_ra(struct net_device *device, const struct net_ipv6 *source,
                      const uint8_t *packet, size_t length) {
  struct net_ra_info info;
  struct net_ipv6 global;

  if (device == NULL || source == NULL)
    return;
  if (net_nd_parse_ra(packet, length, &info) < 0)
    return;

  if (info.router_lifetime != 0)
    device->ipv6_gateway = *source;
  else
    memset(device->ipv6_gateway.bytes, 0, 16);

  if (info.has_prefix && info.prefix_autonomous && info.prefix_on_link &&
      info.prefix_len == 64 && info.prefix_valid_lifetime != 0) {
    global = info.prefix;
    global.bytes[8] = (uint8_t)(device->mac[0] ^ 0x02U);
    global.bytes[9] = device->mac[1];
    global.bytes[10] = device->mac[2];
    global.bytes[11] = 0xff;
    global.bytes[12] = 0xfe;
    global.bytes[13] = device->mac[3];
    global.bytes[14] = device->mac[4];
    global.bytes[15] = device->mac[5];
    device->ipv6_global = global;
    device->ipv6_prefix_len = info.prefix_len;
    {
      char ipv6_text[64];

      net_ipv6_format(&device->ipv6_global, ipv6_text, sizeof(ipv6_text));
      printk("atto: net %s slaac ipv6=%s\n", device->name, ipv6_text);
    }
  }

  if (info.has_rdnss) {
    /* RDNSS is IPv6; DNS resolver is IPv4-only today. Store is not wired. */
  }

  (void)source;
}

void net_nd_input(struct net_device *device, const struct net_ipv6 *source,
                  const struct net_ipv6 *destination, const uint8_t *packet,
                  size_t length) {
  uint8_t type;
  struct net_ipv6 target;
  const uint8_t *option;

  (void)destination;

  if (device == NULL || source == NULL || packet == NULL || length < 16)
    return;

  type = packet[0];
  if (type == 134) {
    /* Router Advertisement */
    net_nd_handle_ra(device, source, packet, length);
    return;
  }

  if (length < 24)
    return;
  memcpy(target.bytes, packet + 8, 16);

  if (type == 135) {
    /* Neighbor Solicitation */
    bool for_us = net_ipv6_equal(&target, &device->ipv6_link_local) ||
                  net_ipv6_equal(&target, &device->ipv6_global);
    struct net_ipv6 reply_destination;

    if (!for_us)
      return;

    option = find_option(packet + 24, length - 24, ND_OPT_SOURCE_LL);
    if (option != NULL && option[1] == 1)
      learn(source, option + 2);

    if (net_ipv6_is_unspecified(source)) {
      memset(reply_destination.bytes, 0, 16);
      reply_destination.bytes[0] = 0xff;
      reply_destination.bytes[1] = 0x02;
      reply_destination.bytes[15] = 0x01;
      send_na(device, &target, &reply_destination, false);
    } else {
      send_na(device, &target, source, true);
    }
    return;
  }

  if (type == 136) {
    /* Neighbor Advertisement */
    if (net_ipv6_equal(&target, &device->ipv6_link_local) ||
        (!net_ipv6_is_unspecified(&device->ipv6_global) &&
         net_ipv6_equal(&target, &device->ipv6_global))) {
      printk("atto: net %s nd6 dad conflict\n", device->name);
      return;
    }
    option = find_option(packet + 24, length - 24, ND_OPT_TARGET_LL);
    if (option != NULL && option[1] == 1)
      learn(&target, option + 2);
    return;
  }
}
