/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/lapic.h>
#include <atto/net.h>
#include <atto/printk.h>
#include <atto/socket.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DHCP_SERVER_PORT 67
#define DHCP_CLIENT_PORT 68
#define DHCP_MAGIC_COOKIE 0x63825363U
#define DHCP_OPTION_END 255
#define DHCP_OPTION_SUBNET 1
#define DHCP_OPTION_ROUTER 3
#define DHCP_OPTION_DNS 6
#define DHCP_OPTION_REQUESTED_IP 50
#define DHCP_OPTION_LEASE 51
#define DHCP_OPTION_MESSAGE_TYPE 53
#define DHCP_OPTION_SERVER_ID 54
#define DHCP_OPTION_PARAM_REQUEST 55

#define DHCP_DISCOVER 1
#define DHCP_OFFER 2
#define DHCP_REQUEST 3
#define DHCP_ACK 5
#define DHCP_NAK 6

#define DHCP_FIXED_SIZE 236
#define DHCP_MAX_OPTIONS 128
#define DHCP_PACKET_SIZE (DHCP_FIXED_SIZE + 4 + DHCP_MAX_OPTIONS)

#define DHCP_TICKS_PER_SEC 100U
#define DHCP_RETRY_TICKS (5U * DHCP_TICKS_PER_SEC)

enum dhcp_state {
  DHCP_STATE_INIT = 0,
  DHCP_STATE_SELECTING,
  DHCP_STATE_REQUESTING,
  DHCP_STATE_BOUND,
  DHCP_STATE_RENEWING,
  DHCP_STATE_REBINDING
};

struct dhcp_lease {
  uint32_t ip;
  uint32_t netmask;
  uint32_t gateway;
  uint32_t dns;
  uint32_t server_id;
  uint32_t lease_time;
};

struct dhcp_client {
  bool active;
  enum dhcp_state state;
  struct net_device *device;
  struct net_socket *socket;
  uint32_t xid;
  uint32_t server_id;
  uint32_t lease_time;
  uint64_t t1_tick;
  uint64_t t2_tick;
  uint64_t expire_tick;
  uint64_t next_send_tick;
  struct dhcp_lease pending_offer;
};

static struct dhcp_client dhcp_client;

static uint32_t read_be32_buf(const uint8_t *data) {
  return net_read_be32(data);
}

static size_t add_option_u8(uint8_t *options, size_t size, uint8_t code,
                            uint8_t value) {
  if (size + 3 > DHCP_MAX_OPTIONS)
    return size;
  options[size++] = code;
  options[size++] = 1;
  options[size++] = value;
  return size;
}

static size_t add_option_ip(uint8_t *options, size_t size, uint8_t code,
                            uint32_t value) {
  if (size + 6 > DHCP_MAX_OPTIONS)
    return size;
  options[size++] = code;
  options[size++] = 4;
  memcpy(options + size, &value, 4);
  size += 4;
  return size;
}

static size_t add_option_end(uint8_t *options, size_t size) {
  if (size + 1 > DHCP_MAX_OPTIONS)
    return size;
  options[size++] = DHCP_OPTION_END;
  return size;
}

static size_t build_dhcp(uint8_t *packet, uint32_t xid, uint8_t message_type,
                         const uint8_t mac[NET_MAC_SIZE], uint32_t ciaddr,
                         uint32_t requested_ip, uint32_t server_id,
                         bool broadcast) {
  uint8_t options[DHCP_MAX_OPTIONS];
  size_t options_size = 0;
  static const uint8_t params[] = {DHCP_OPTION_SUBNET, DHCP_OPTION_ROUTER,
                                   DHCP_OPTION_DNS, DHCP_OPTION_LEASE};

  memset(packet, 0, DHCP_PACKET_SIZE);
  packet[0] = 1;
  packet[1] = 1;
  packet[2] = 6;
  net_write_be32(packet + 4, xid);
  net_write_be16(packet + 8, 0);
  net_write_be16(packet + 10, broadcast ? 0x8000 : 0x0000);
  memcpy(&packet[12], &ciaddr, sizeof(ciaddr));
  memcpy(packet + 28, mac, NET_MAC_SIZE);

  net_write_be32(packet + DHCP_FIXED_SIZE, DHCP_MAGIC_COOKIE);
  options_size = add_option_u8(options, options_size, DHCP_OPTION_MESSAGE_TYPE,
                               message_type);
  if (requested_ip != 0)
    options_size = add_option_ip(options, options_size,
                                 DHCP_OPTION_REQUESTED_IP, requested_ip);
  if (server_id != 0)
    options_size =
        add_option_ip(options, options_size, DHCP_OPTION_SERVER_ID, server_id);
  if (options_size + 2 + sizeof(params) <= DHCP_MAX_OPTIONS) {
    options[options_size++] = DHCP_OPTION_PARAM_REQUEST;
    options[options_size++] = (uint8_t)sizeof(params);
    memcpy(options + options_size, params, sizeof(params));
    options_size += sizeof(params);
  }
  options_size = add_option_end(options, options_size);
  memcpy(packet + DHCP_FIXED_SIZE + 4, options, options_size);
  return DHCP_FIXED_SIZE + 4 + options_size;
}

static bool parse_dhcp(const uint8_t *packet, size_t length, uint32_t xid,
                       struct dhcp_lease *lease, uint8_t *message_type) {
  size_t offset;
  uint8_t type = 0;

  if (packet == NULL || lease == NULL || length < DHCP_FIXED_SIZE + 4)
    return false;
  if (packet[0] != 2 || packet[1] != 1 || packet[2] != 6)
    return false;
  if (read_be32_buf(packet + 4) != xid)
    return false;
  if (read_be32_buf(packet + DHCP_FIXED_SIZE) != DHCP_MAGIC_COOKIE)
    return false;

  memset(lease, 0, sizeof(*lease));
  memcpy(&lease->ip, packet + 16, 4);

  offset = DHCP_FIXED_SIZE + 4;
  while (offset < length) {
    uint8_t code = packet[offset++];
    uint8_t len;

    if (code == 0)
      continue;
    if (code == DHCP_OPTION_END)
      break;
    if (offset >= length)
      return false;
    len = packet[offset++];
    if (offset + len > length)
      return false;

    if (code == DHCP_OPTION_MESSAGE_TYPE && len == 1)
      type = packet[offset];
    else if (code == DHCP_OPTION_SUBNET && len == 4)
      memcpy(&lease->netmask, packet + offset, 4);
    else if (code == DHCP_OPTION_ROUTER && len >= 4)
      memcpy(&lease->gateway, packet + offset, 4);
    else if (code == DHCP_OPTION_DNS && len >= 4)
      memcpy(&lease->dns, packet + offset, 4);
    else if (code == DHCP_OPTION_SERVER_ID && len == 4)
      memcpy(&lease->server_id, packet + offset, 4);
    else if (code == DHCP_OPTION_LEASE && len == 4)
      lease->lease_time = read_be32_buf(packet + offset);

    offset += len;
  }

  if (type == 0)
    return false;
  if (message_type != NULL)
    *message_type = type;
  return true;
}

static void dhcp_delay(void) {
  unsigned int i;

  for (i = 0; i < 5000; i++)
    __asm__ volatile("pause");
}

static void dhcp_log_ipv4(const char *prefix, uint32_t address) {
  printk("%s%u.%u.%u.%u\n", prefix, (unsigned int)(address & 0xffU),
         (unsigned int)((address >> 8) & 0xffU),
         (unsigned int)((address >> 16) & 0xffU),
         (unsigned int)((address >> 24) & 0xffU));
}

static uint64_t dhcp_seconds_to_ticks(uint32_t seconds) {
  return (uint64_t)seconds * DHCP_TICKS_PER_SEC;
}

static void dhcp_set_timers(struct dhcp_client *client,
                            const struct dhcp_lease *lease) {
  uint64_t now = lapic_timer_ticks();
  uint32_t t1_sec;
  uint32_t t2_sec;

  client->lease_time = lease->lease_time;
  client->server_id = lease->server_id;

  if (lease->lease_time == 0 || lease->lease_time == 0xffffffffU) {
    client->t1_tick = UINT64_MAX;
    client->t2_tick = UINT64_MAX;
    client->expire_tick = UINT64_MAX;
    return;
  }

  t1_sec = lease->lease_time / 2U;
  t2_sec = (lease->lease_time / 8U) * 7U;
  if (t1_sec == 0)
    t1_sec = 1;
  if (t2_sec <= t1_sec)
    t2_sec = t1_sec + 1;
  if (t2_sec >= lease->lease_time && lease->lease_time > 1)
    t2_sec = lease->lease_time - 1;

  client->t1_tick = now + dhcp_seconds_to_ticks(t1_sec);
  client->t2_tick = now + dhcp_seconds_to_ticks(t2_sec);
  client->expire_tick = now + dhcp_seconds_to_ticks(lease->lease_time);
}

static void dhcp_apply_lease(struct net_device *device,
                             const struct dhcp_lease *offer,
                             const struct dhcp_lease *ack) {
  uint32_t netmask = ack->netmask;
  uint32_t gateway = ack->gateway;
  uint32_t dns = ack->dns;

  if (dns == 0)
    dns = offer->dns;
  if (gateway == 0)
    gateway = offer->gateway;
  if (netmask == 0)
    netmask = offer->netmask;
  if (netmask == 0)
    netmask = NET_IPV4(255, 255, 255, 0);
  if (dns == 0)
    dns = NET_IPV4(10, 0, 2, 3);

  net_configure(device, ack->ip, netmask, gateway, dns);
}

static int dhcp_send_packet(struct net_device *device, uint32_t xid,
                            uint8_t message_type, uint32_t ciaddr,
                            uint32_t requested_ip, uint32_t server_id,
                            uint32_t destination, bool broadcast) {
  uint8_t packet[DHCP_PACKET_SIZE];
  size_t length;

  length = build_dhcp(packet, xid, message_type, device->mac, ciaddr,
                      requested_ip, server_id, broadcast);
  if (destination == NET_IPV4(255, 255, 255, 255))
    return net_udp_send_from(0, destination, DHCP_CLIENT_PORT, DHCP_SERVER_PORT,
                             packet, length);
  return net_udp_send_from(ciaddr, destination, DHCP_CLIENT_PORT,
                           DHCP_SERVER_PORT, packet, length);
}

static int dhcp_exchange(struct net_socket *socket, struct net_device *device,
                         uint32_t xid, uint8_t send_type, uint8_t expect_type,
                         uint32_t requested_ip, uint32_t server_id,
                         struct dhcp_lease *lease) {
  uint8_t reply[NET_MAX_PAYLOAD];
  unsigned int spin = 0;
  unsigned int next_send = 0;
  const unsigned int limit = 5000;

  while (spin < limit) {
    if (spin >= next_send) {
      (void)dhcp_send_packet(device, xid, send_type, 0, requested_ip, server_id,
                             NET_IPV4(255, 255, 255, 255), true);
      next_send = spin + 250;
    }

    for (;;) {
      int family = 0;
      uint32_t source = 0;
      uint16_t source_port = 0;
      uint8_t message_type = 0;
      int result = net_socket_recvfrom(socket, reply, sizeof(reply), &family,
                                       &source, &source_port);

      (void)family;
      (void)source;
      (void)source_port;
      if (result == -EAGAIN)
        break;
      if (result < 0)
        return result;
      if (parse_dhcp(reply, (size_t)result, xid, lease, &message_type) &&
          message_type == expect_type)
        return 0;
    }

    cpu_enable_interrupts();
    net_poll();
    dhcp_delay();
    cpu_disable_interrupts();
    spin++;
  }

  return -ETIMEDOUT;
}

static void dhcp_restart(struct dhcp_client *client) {
  if (client->device == NULL)
    return;

  net_configure(client->device, 0, 0, 0, 0);
  client->state = DHCP_STATE_INIT;
  client->server_id = 0;
  client->lease_time = 0;
  client->t1_tick = 0;
  client->t2_tick = 0;
  client->expire_tick = 0;
  client->next_send_tick = 0;
  memset(&client->pending_offer, 0, sizeof(client->pending_offer));
  client->xid ^= 0x6d59a13dU;
  printk("atto: dhcp lease expired, restarting discovery\n");
}

static void dhcp_send_renew(struct dhcp_client *client) {
  uint64_t now = lapic_timer_ticks();

  if (client->device == NULL)
    return;
  if (client->next_send_tick != 0 && now < client->next_send_tick)
    return;

  if (client->state == DHCP_STATE_RENEWING) {
    (void)dhcp_send_packet(client->device, client->xid, DHCP_REQUEST,
                           client->device->ipv4, 0, 0, client->server_id,
                           false);
  } else if (client->state == DHCP_STATE_REBINDING) {
    (void)dhcp_send_packet(client->device, client->xid, DHCP_REQUEST,
                           client->device->ipv4, 0, 0,
                           NET_IPV4(255, 255, 255, 255), true);
  }
  client->next_send_tick = now + DHCP_RETRY_TICKS;
}

static void dhcp_handle_reply(struct dhcp_client *client,
                              const struct dhcp_lease *lease,
                              uint8_t message_type) {
  struct dhcp_lease applied = *lease;

  if (message_type == DHCP_NAK) {
    printk("atto: dhcp renew NAK\n");
    dhcp_restart(client);
    return;
  }
  if (message_type != DHCP_ACK)
    return;
  if (applied.ip == 0 || applied.ip != client->device->ipv4)
    return;

  if (applied.netmask == 0)
    applied.netmask = client->device->netmask;
  if (applied.gateway == 0)
    applied.gateway = client->device->gateway;
  if (applied.dns == 0)
    applied.dns = client->device->dns;
  if (applied.server_id == 0)
    applied.server_id = client->server_id;
  if (applied.lease_time == 0)
    applied.lease_time = client->lease_time;

  net_configure(client->device, applied.ip, applied.netmask, applied.gateway,
                applied.dns);
  dhcp_set_timers(client, &applied);
  client->state = DHCP_STATE_BOUND;
  client->next_send_tick = 0;
  dhcp_log_ipv4("atto: dhcp renewed ip=", applied.ip);
}

/*
 * Drive DHCP lease renewal from the network poll path (process context).
 * The LAPIC timer provides the tick source (nominal 100 Hz, see
 * net/socket.c). This function is non-blocking and never tears down a
 * working lease before T2/expiry.
 */

void net_dhcp_tick(void) {
  struct dhcp_client *client = &dhcp_client;
  uint64_t now;
  uint8_t reply[NET_MAX_PAYLOAD];

  if (!client->active || client->device == NULL || client->socket == NULL)
    return;

  now = lapic_timer_ticks();

  if (client->state == DHCP_STATE_INIT) {
    if (client->next_send_tick == 0 || now >= client->next_send_tick) {
      (void)dhcp_send_packet(client->device, client->xid, DHCP_DISCOVER, 0, 0,
                             0, NET_IPV4(255, 255, 255, 255), true);
      client->next_send_tick = now + DHCP_RETRY_TICKS;
      client->state = DHCP_STATE_SELECTING;
    }
  } else if (client->state == DHCP_STATE_SELECTING) {
    if (now >= client->next_send_tick) {
      (void)dhcp_send_packet(client->device, client->xid, DHCP_DISCOVER, 0, 0,
                             0, NET_IPV4(255, 255, 255, 255), true);
      client->next_send_tick = now + DHCP_RETRY_TICKS;
    }
  } else if (client->state == DHCP_STATE_REQUESTING) {
    if (now >= client->next_send_tick) {
      (void)dhcp_send_packet(client->device, client->xid, DHCP_REQUEST, 0,
                             client->pending_offer.ip,
                             client->pending_offer.server_id,
                             NET_IPV4(255, 255, 255, 255), true);
      client->next_send_tick = now + DHCP_RETRY_TICKS;
    }
  } else {
    if (client->expire_tick != UINT64_MAX && now >= client->expire_tick) {
      dhcp_restart(client);
      return;
    }

    if (client->state == DHCP_STATE_BOUND && client->t1_tick != UINT64_MAX &&
        now >= client->t1_tick) {
      client->state = DHCP_STATE_RENEWING;
      client->next_send_tick = 0;
      printk("atto: dhcp renewing\n");
    }
    if ((client->state == DHCP_STATE_BOUND ||
         client->state == DHCP_STATE_RENEWING) &&
        client->t2_tick != UINT64_MAX && now >= client->t2_tick) {
      client->state = DHCP_STATE_REBINDING;
      client->next_send_tick = 0;
      printk("atto: dhcp rebinding\n");
    }

    if (client->state == DHCP_STATE_RENEWING ||
        client->state == DHCP_STATE_REBINDING)
      dhcp_send_renew(client);
  }

  for (;;) {
    int family = 0;
    uint32_t source = 0;
    uint16_t source_port = 0;
    struct dhcp_lease lease;
    uint8_t message_type = 0;
    int result = net_socket_recvfrom(client->socket, reply, sizeof(reply),
                                     &family, &source, &source_port);

    (void)family;
    (void)source;
    (void)source_port;
    if (result == -EAGAIN || result < 0)
      break;
    if (!parse_dhcp(reply, (size_t)result, client->xid, &lease, &message_type))
      continue;

    if ((client->state == DHCP_STATE_SELECTING ||
         client->state == DHCP_STATE_INIT) &&
        message_type == DHCP_OFFER && lease.ip != 0) {
      client->pending_offer = lease;
      client->state = DHCP_STATE_REQUESTING;
      client->next_send_tick = 0;
      (void)dhcp_send_packet(client->device, client->xid, DHCP_REQUEST, 0,
                             lease.ip, lease.server_id,
                             NET_IPV4(255, 255, 255, 255), true);
      client->next_send_tick = now + DHCP_RETRY_TICKS;
      continue;
    }

    if (client->state == DHCP_STATE_REQUESTING && message_type == DHCP_ACK &&
        lease.ip != 0) {
      struct dhcp_lease offer = client->pending_offer;

      if (lease.server_id == 0)
        lease.server_id = offer.server_id;
      if (lease.lease_time == 0)
        lease.lease_time = offer.lease_time;
      dhcp_apply_lease(client->device, &offer, &lease);
      dhcp_set_timers(client, &lease);
      client->state = DHCP_STATE_BOUND;
      client->next_send_tick = 0;
      dhcp_log_ipv4("atto: dhcp ip=", client->device->ipv4);
      continue;
    }

    if (client->state == DHCP_STATE_REQUESTING && message_type == DHCP_NAK) {
      client->state = DHCP_STATE_INIT;
      client->next_send_tick = 0;
      continue;
    }

    if (client->state == DHCP_STATE_RENEWING ||
        client->state == DHCP_STATE_REBINDING) {
      dhcp_handle_reply(client, &lease, message_type);
      if (client->state == DHCP_STATE_INIT)
        return;
    }
  }
}

int net_dhcp_configure(struct net_device *device, uint32_t *ip,
                       uint32_t *netmask, uint32_t *gateway, uint32_t *dns) {
  struct net_socket *socket;
  struct dhcp_lease offer;
  struct dhcp_lease ack;
  uint32_t xid;
  int result;

  if (device == NULL)
    device = net_default();
  if (device == NULL || strcmp(device->name, "lo") == 0)
    return -ENODEV;

  /*
   * A renewal socket may already own the client port. Close it before the
   * blocking bootstrap exchange binds a temporary socket.
   */
  if (dhcp_client.socket != NULL) {
    net_socket_free(dhcp_client.socket);
    dhcp_client.socket = NULL;
  }
  dhcp_client.active = false;
  dhcp_client.state = DHCP_STATE_INIT;

  socket = net_socket_alloc(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (socket == NULL)
    return -ENOMEM;

  result = net_socket_bind(socket, AF_INET, NULL, DHCP_CLIENT_PORT);
  if (result < 0) {
    net_socket_free(socket);
    return result;
  }

  xid = ((uint32_t)device->mac[2] << 24) ^ ((uint32_t)device->mac[3] << 16) ^
        ((uint32_t)device->mac[4] << 8) ^ (uint32_t)device->mac[5] ^
        0x6174746fU;

  result = dhcp_exchange(socket, device, xid, DHCP_DISCOVER, DHCP_OFFER, 0, 0,
                         &offer);
  if (result < 0) {
    net_socket_free(socket);
    return result;
  }

  result = dhcp_exchange(socket, device, xid, DHCP_REQUEST, DHCP_ACK, offer.ip,
                         offer.server_id, &ack);
  if (result < 0) {
    net_socket_free(socket);
    return result;
  }

  if (ack.server_id == 0)
    ack.server_id = offer.server_id;
  if (ack.lease_time == 0)
    ack.lease_time = offer.lease_time;
  dhcp_apply_lease(device, &offer, &ack);
  dhcp_log_ipv4("atto: dhcp ip=", ack.ip);

  /* Keep a bound socket for renewal ACK/NAK reception. */
  dhcp_client.socket = socket;
  dhcp_client.active = true;
  dhcp_client.state = DHCP_STATE_BOUND;
  dhcp_client.device = device;
  dhcp_client.xid = xid;
  dhcp_set_timers(&dhcp_client, &ack);
  dhcp_client.next_send_tick = 0;

  if (ip != NULL)
    *ip = device->ipv4;
  if (netmask != NULL)
    *netmask = device->netmask;
  if (gateway != NULL)
    *gateway = device->gateway;
  if (dns != NULL)
    *dns = device->dns;
  return 0;
}
