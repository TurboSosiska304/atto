/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/printk.h>
#include <atto/string.h>

#include "net_internal.h"

#ifdef CONFIG_ATTO_RUST_NET80211
#include <atto/net80211_rust.h>
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static struct net_device *devices;

void net_init(void) {
  devices = NULL;
  net_arp_init();
  net_nd_init();
  net_loopback_init();
#ifdef CONFIG_ATTO_RUST_NET80211
  net80211_rust_log_version();
#endif
}

bool net_register(struct net_device *device) {
  struct net_device *cursor;

  if (device == NULL || device->ops == NULL || device->ops->transmit == NULL)
    return false;

  for (cursor = devices; cursor != NULL; cursor = cursor->next) {
    if (strcmp(cursor->name, device->name) == 0)
      return false;
  }

  if (device->mtu == 0)
    device->mtu = NET_MAX_PAYLOAD;
  device->up = true;
  device->next = devices;
  devices = device;
  return true;
}

bool net_unregister(struct net_device *device) {
  struct net_device *cursor;
  struct net_device *prev = NULL;

  if (device == NULL)
    return false;

  for (cursor = devices; cursor != NULL; prev = cursor, cursor = cursor->next) {
    if (cursor != device)
      continue;
    if (prev == NULL)
      devices = cursor->next;
    else
      prev->next = cursor->next;
    cursor->next = NULL;
    cursor->up = false;
    return true;
  }

  return false;
}

struct net_device *net_first(void) {
  return devices;
}

struct net_device *net_next(const struct net_device *device) {
  if (device == NULL)
    return devices;

  return device->next;
}

struct net_device *net_default(void) {
  struct net_device *device;

  for (device = devices; device != NULL; device = device->next) {
    if (device->up && strcmp(device->name, "lo") != 0)
      return device;
  }

  return net_loopback_device();
}

/**
 * Mark a network device as carrying traffic.
 *
 * A device can be registered and visible in the device list while its link
 * is down, for example a wireless interface that has not associated yet.
 * net_default() skips such devices so traffic keeps using a working link.
 *
 * \param device device to update, ignored when NULL
 * \param up true once the link can transmit, false when it goes down
 */
void net_set_link(struct net_device *device, bool up) {
  if (device == NULL)
    return;

  device->up = up;
}

void net_configure_default(void) {
  struct net_device *loopback = net_loopback_device();
  struct net_device *device = net_default();

  if (loopback != NULL) {
    struct net_ipv6 loopback_addr;

    net_configure(loopback, NET_IPV4(127, 0, 0, 1), NET_IPV4(255, 0, 0, 0), 0,
                  0);
    memset(loopback_addr.bytes, 0, sizeof(loopback_addr.bytes));
    loopback_addr.bytes[15] = 1;
    loopback->ipv6_link_local = loopback_addr;
    loopback->ipv6_global = loopback_addr;
    loopback->ipv6_prefix_len = 128;
    memset(loopback->ipv6_gateway.bytes, 0,
           sizeof(loopback->ipv6_gateway.bytes));
    loopback->ipv6_enabled = true;
  }

  if (device == NULL || strcmp(device->name, "lo") == 0)
    return;

  net_configure(device, NET_IPV4(10, 0, 2, 15), NET_IPV4(255, 255, 255, 0),
                NET_IPV4(10, 0, 2, 2), NET_IPV4(10, 0, 2, 3));

  net_ipv6_make_link_local(&device->ipv6_link_local, device->mac);
  memset(device->ipv6_global.bytes, 0, sizeof(device->ipv6_global.bytes));
  device->ipv6_global.bytes[0] = 0xfe;
  device->ipv6_global.bytes[1] = 0xc0;
  device->ipv6_global.bytes[14] = 0x00;
  device->ipv6_global.bytes[15] = 0x15;
  device->ipv6_prefix_len = 64;
  memset(device->ipv6_gateway.bytes, 0, sizeof(device->ipv6_gateway.bytes));
  device->ipv6_gateway.bytes[0] = 0xfe;
  device->ipv6_gateway.bytes[1] = 0xc0;
  device->ipv6_gateway.bytes[14] = 0x00;
  device->ipv6_gateway.bytes[15] = 0x02;
  device->ipv6_enabled = true;
  net_nd_send_rs(device);
}

static bool dhcp_tick_running;

void net_poll(void) {
  struct net_device *device;

  net_ipv4_poll();

  for (device = devices; device != NULL; device = device->next) {
    if (device->up && device->ops != NULL && device->ops->poll != NULL)
      device->ops->poll(device);
  }

  if (!dhcp_tick_running) {
    dhcp_tick_running = true;
    net_dhcp_tick();
    dhcp_tick_running = false;
  }
  net_tcp_tick();
  net_nd_tick();
}

void net_receive(struct net_device *device, const void *frame, size_t length) {
  const uint8_t *bytes = frame;
  uint16_t ethertype;

  if (device == NULL || frame == NULL || length < NET_ETHERNET_HEADER)
    return;

  ethertype = net_read_be16(bytes + 12);
  if (ethertype == NET_ETHERTYPE_ARP)
    net_arp_input(device, bytes + NET_ETHERNET_HEADER,
                  length - NET_ETHERNET_HEADER);
  else if (ethertype == NET_ETHERTYPE_IPV4)
    net_ipv4_input(device, bytes + NET_ETHERNET_HEADER,
                   length - NET_ETHERNET_HEADER);
  else if (ethertype == NET_ETHERTYPE_IPV6)
    net_ipv6_input(device, bytes + NET_ETHERNET_HEADER,
                   length - NET_ETHERNET_HEADER);
}

static void format_ipv4(uint32_t address, char *buffer, size_t size) {
  unsigned int a = (unsigned int)(address & 0xffU);
  unsigned int b = (unsigned int)((address >> 8) & 0xffU);
  unsigned int c = (unsigned int)((address >> 16) & 0xffU);
  unsigned int d = (unsigned int)((address >> 24) & 0xffU);
  size_t position = 0;
  unsigned int values[4] = {a, b, c, d};
  size_t index;

  for (index = 0; index < 4; index++) {
    unsigned int value = values[index];
    char digits[4];
    size_t count = 0;

    if (position + 4 >= size)
      break;
    if (value == 0) {
      buffer[position++] = '0';
    } else {
      while (value != 0 && count < sizeof(digits)) {
        digits[count++] = (char)('0' + (value % 10U));
        value /= 10U;
      }
      while (count > 0)
        buffer[position++] = digits[--count];
    }
    if (index != 3)
      buffer[position++] = '.';
  }
  buffer[position] = '\0';
}

void net_configure(struct net_device *device, uint32_t ipv4, uint32_t netmask,
                   uint32_t gateway, uint32_t dns) {
  char address[16];
  char gateway_text[16];
  char dns_text[16];

  if (device == NULL)
    return;

  device->ipv4 = ipv4;
  device->netmask = netmask;
  device->gateway = gateway;
  device->dns = dns;

  format_ipv4(ipv4, address, sizeof(address));
  format_ipv4(gateway, gateway_text, sizeof(gateway_text));
  format_ipv4(dns, dns_text, sizeof(dns_text));
  printk("atto: netcfg %s ip=%s gw=%s dns=%s\n", device->name, address,
         gateway_text, dns_text);
}

void net_print_devices(void) {
  struct net_device *device;

  for (device = devices; device != NULL; device = device->next) {
    char address[16];
    char dns[16];

    format_ipv4(device->ipv4, address, sizeof(address));
    format_ipv4(device->dns, dns, sizeof(dns));
    printk("atto: net %s mac=%02x:%02x:%02x:%02x:%02x:%02x ip=%s dns=%s\n",
           device->name, (unsigned int)device->mac[0],
           (unsigned int)device->mac[1], (unsigned int)device->mac[2],
           (unsigned int)device->mac[3], (unsigned int)device->mac[4],
           (unsigned int)device->mac[5], address, dns);
    if (device->ipv6_enabled) {
      char ipv6_text[64];

      net_ipv6_format(&device->ipv6_link_local, ipv6_text, sizeof(ipv6_text));
      printk("atto: net %s ipv6=%s\n", device->name, ipv6_text);
      net_ipv6_format(&device->ipv6_global, ipv6_text, sizeof(ipv6_text));
      printk("atto: net %s ipv6-global=%s\n", device->name, ipv6_text);
    }
  }
}
