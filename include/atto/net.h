/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_MAX_FRAME 1536
#define NET_MAX_PAYLOAD 1472
#define NET_MAC_SIZE 6
#define NET_MAX_DEVICES 8

#define NET_ETHERNET_HEADER 14
#define NET_IPV4_HEADER 20
#define NET_UDP_HEADER 8
#define NET_ICMP_HEADER 8

#define NET_ETHERTYPE_IPV4 0x0800
#define NET_ETHERTYPE_ARP 0x0806
#define NET_IPPROTO_ICMP 1
#define NET_IPPROTO_TCP 6
#define NET_IPPROTO_UDP 17

/* Addresses are stored so that storing the uint32_t on little-endian x86
 * produces the network byte order. */
#define NET_IPV4(a, b, c, d)                                                   \
  ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) |              \
   ((uint32_t)(d) << 24))

static inline uint16_t net_htons(uint16_t value) {
  return (uint16_t)((value << 8) | (value >> 8));
}

static inline uint16_t net_ntohs(uint16_t value) {
  return net_htons(value);
}

static inline uint32_t net_htonl(uint32_t value) {
  return __builtin_bswap32(value);
}

static inline uint32_t net_ntohl(uint32_t value) {
  return __builtin_bswap32(value);
}

struct net_device;

struct net_ops {
  int (*transmit)(struct net_device *device, const void *frame, size_t length);
  void (*poll)(struct net_device *device);
};

struct net_device {
  char name[16];
  uint8_t mac[NET_MAC_SIZE];
  uint32_t mtu;
  bool up;
  uint32_t ipv4;
  uint32_t netmask;
  uint32_t gateway;
  uint32_t dns;
  const struct net_ops *ops;
  void *private_data;
  struct net_device *next;
};

void net_init(void);
bool net_register(struct net_device *device);
struct net_device *net_first(void);
struct net_device *net_next(const struct net_device *device);
struct net_device *net_default(void);
void net_configure_default(void);
void net_configure(struct net_device *device, uint32_t ipv4, uint32_t netmask,
                   uint32_t gateway, uint32_t dns);
void net_poll(void);
void net_receive(struct net_device *device, const void *frame, size_t length);
int net_send_ipv4(uint32_t destination, uint8_t protocol, const void *payload,
                  size_t length);
void net_print_devices(void);

int net_dhcp_configure(struct net_device *device, uint32_t *ip,
                       uint32_t *netmask, uint32_t *gateway, uint32_t *dns);
int net_dns_resolve(const char *name, uint32_t *address);
int net_dns_query(const char *name, uint32_t server, uint32_t *address);
