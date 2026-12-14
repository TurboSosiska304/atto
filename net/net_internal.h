/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/net.h>
#include <atto/socket.h>
#include <atto/wait.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_TCP_HEADER 20
#define NET_TCP_MSS 1460
#define NET_TCP_WINDOW 8192
#define NET_TCP_MAX_RETRIES 5
#define NET_TCP_RETRANSMIT_TICKS 100
#define NET_TCP_TIME_WAIT_TICKS 200
#define NET_TCP_BACKLOG 4
#define NET_TCP_RX_SIZE 4096

#define TCP_FLAG_FIN 0x01
#define TCP_FLAG_SYN 0x02
#define TCP_FLAG_RST 0x04
#define TCP_FLAG_PSH 0x08
#define TCP_FLAG_ACK 0x10

enum net_tcp_state {
  TCP_CLOSED = 0,
  TCP_LISTEN,
  TCP_SYN_SENT,
  TCP_SYN_RECEIVED,
  TCP_ESTABLISHED,
  TCP_FIN_WAIT_1,
  TCP_FIN_WAIT_2,
  TCP_CLOSE_WAIT,
  TCP_CLOSING,
  TCP_LAST_ACK,
  TCP_TIME_WAIT,
};

enum net_socket_kind {
  NET_SOCKET_UDP = 1,
  NET_SOCKET_ICMP = 2,
  NET_SOCKET_TCP = 3,
};

struct net_datagram {
  int family;
  uint32_t address;
  struct net_ipv6 address6;
  uint16_t port;
  size_t length;
  uint8_t data[NET_MAX_PAYLOAD];
};

struct net_tcp {
  enum net_tcp_state state;
  uint32_t local_address;
  struct net_ipv6 local_address6;
  uint16_t local_port;
  uint32_t remote_address;
  struct net_ipv6 remote_address6;
  uint16_t remote_port;
  uint32_t snd_una;
  uint32_t snd_nxt;
  uint32_t rcv_nxt;
  uint16_t recv_window;
  bool fin_received;
  bool fin_sent;
  bool reset;
  bool accepted;
  uint8_t rx[NET_TCP_RX_SIZE];
  size_t rx_head;
  size_t rx_tail;
  size_t rx_count;
  uint8_t tx[NET_MAX_PAYLOAD];
  size_t tx_len;
  uint32_t tx_seq;
  uint8_t tx_flags;
  bool tx_with_mss;
  bool tx_pending;
  uint64_t tx_ticks;
  unsigned int tx_retries;
  uint64_t time_wait_ticks;
  struct net_socket *pending[NET_TCP_BACKLOG];
  unsigned int pending_count;
  unsigned int backlog;
};

struct net_socket {
  bool used;
  int family;
  enum net_socket_kind kind;
  uint32_t local_address;
  struct net_ipv6 local_address6;
  uint16_t local_port;
  uint32_t remote_address;
  struct net_ipv6 remote_address6;
  uint16_t remote_port;
  bool connected;
  uint16_t icmp_id;
  uint16_t icmp_sequence;
  unsigned int head;
  unsigned int tail;
  unsigned int count;
  struct net_datagram queue[4];
  struct net_tcp tcp;
  struct net_socket *next;
  struct wait_queue wait;
  bool nonblock;
  bool reuseaddr;
  bool shut_rd;
  bool shut_wr;
  int so_error;
  uint64_t rcv_timeout_ticks;
  uint64_t snd_timeout_ticks;
};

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
void net_ipv4_poll(void);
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

void net_ipv6_input(struct net_device *device, const uint8_t *packet,
                    size_t length);
int net_send_ipv6(const struct net_ipv6 *destination, uint8_t next_header,
                  const void *payload, size_t length);
int net_send_ipv6_from(struct net_device *device, const struct net_ipv6 *source,
                       const struct net_ipv6 *destination, uint8_t next_header,
                       const void *payload, size_t length);
uint16_t net_checksum_parts(const void *first, size_t first_length,
                            const void *second, size_t second_length);
uint16_t net_ipv6_upper_checksum(const struct net_ipv6 *source,
                                 const struct net_ipv6 *destination,
                                 uint8_t next_header, const void *payload,
                                 size_t length);
bool net_ipv6_local(const struct net_ipv6 *address);

void net_nd_init(void);
void net_nd_input(struct net_device *device, const struct net_ipv6 *source,
                  const struct net_ipv6 *destination, const uint8_t *packet,
                  size_t length);
bool net_nd_resolve(struct net_device *device, const struct net_ipv6 *address,
                    uint8_t mac[NET_MAC_SIZE]);
void net_nd_request(struct net_device *device, const struct net_ipv6 *address);
void net_nd_tick(void);
void net_nd_send_rs(struct net_device *device);

struct net_ra_info {
  uint8_t cur_hop_limit;
  bool managed;
  bool other;
  uint16_t router_lifetime;
  uint32_t reachable_time;
  uint32_t retrans_timer;
  struct net_ipv6 prefix;
  uint8_t prefix_len;
  bool prefix_on_link;
  bool prefix_autonomous;
  uint32_t prefix_valid_lifetime;
  uint32_t prefix_preferred_lifetime;
  bool has_prefix;
  struct net_ipv6 rdnss;
  bool has_rdnss;
};

int net_nd_parse_ra(const uint8_t *packet, size_t length,
                    struct net_ra_info *info);
void net_nd_handle_ra(struct net_device *device, const struct net_ipv6 *source,
                      const uint8_t *packet, size_t length);

void net_icmpv6_input(struct net_device *device, const struct net_ipv6 *source,
                      const struct net_ipv6 *destination, const uint8_t *packet,
                      size_t length);
int net_icmpv6_send_echo(const struct net_ipv6 *destination, const void *data,
                         size_t length, uint16_t identifier, uint16_t sequence);
void net_icmpv6_receive(const struct net_ipv6 *source, const uint8_t *packet,
                        size_t length);

void net_udp6_input(const struct net_ipv6 *source,
                    const struct net_ipv6 *destination, const uint8_t *packet,
                    size_t length);
int net_udp6_send(const struct net_ipv6 *source_address,
                  const struct net_ipv6 *destination, uint16_t source_port,
                  uint16_t destination_port, const void *data, size_t length);
void net_udp6_receive(const struct net_ipv6 *source,
                      const struct net_ipv6 *destination, uint16_t source_port,
                      uint16_t destination_port, const uint8_t *data,
                      size_t length);

void net_tcp_input(uint32_t source, uint32_t destination, const uint8_t *packet,
                   size_t length);
void net_tcp_input6(const struct net_ipv6 *source,
                    const struct net_ipv6 *destination, const uint8_t *packet,
                    size_t length);
int net_tcp_connect(struct net_socket *socket, uint32_t address, uint16_t port);
int net_tcp_connect6(struct net_socket *socket, const struct net_ipv6 *address,
                     uint16_t port);
int net_tcp_listen(struct net_socket *socket, int backlog);
struct net_socket *net_tcp_accept(struct net_socket *socket, uint32_t *address,
                                  uint16_t *port);
struct net_socket *net_tcp_accept6(struct net_socket *socket,
                                   struct net_ipv6 *address, uint16_t *port);
int net_tcp_send(struct net_socket *socket, const void *data, size_t length);
int net_tcp_recv(struct net_socket *socket, void *data, size_t length);
int net_tcp_close(struct net_socket *socket);
void net_tcp_tick(void);
bool net_tcp_socket_used(const struct net_socket *socket);

void net_icmp_receive(uint32_t source, const uint8_t *packet, size_t length);
void net_udp_receive(uint32_t source, uint32_t destination,
                     uint16_t source_port, uint16_t destination_port,
                     const uint8_t *data, size_t length);

void net_dhcp_tick(void);

struct net_socket *net_socket_first(void);
struct net_socket *net_socket_find_tcp_listener(uint16_t port,
                                                uint32_t local_address);
struct net_socket *net_socket_find_tcp_listener6(uint16_t port,
                                                 const struct net_ipv6 *local);
struct net_socket *net_socket_find_tcp(uint32_t local_address,
                                       uint16_t local_port,
                                       uint32_t remote_address,
                                       uint16_t remote_port);
struct net_socket *net_socket_find_tcp6(const struct net_ipv6 *local_address,
                                        uint16_t local_port,
                                        const struct net_ipv6 *remote_address,
                                        uint16_t remote_port);
void net_tcp_notify_error6(const struct net_ipv6 *local, uint16_t local_port,
                           const struct net_ipv6 *remote, uint16_t remote_port,
                           int error);

static inline uint16_t net_read_be16(const uint8_t *data) {
  return (uint16_t)(((uint16_t)data[0] << 8) | data[1]);
}

static inline uint32_t net_read_be32(const uint8_t *data) {
  return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
         ((uint32_t)data[2] << 8) | data[3];
}

static inline void net_write_be16(uint8_t *data, uint16_t value) {
  data[0] = (uint8_t)(value >> 8);
  data[1] = (uint8_t)value;
}

static inline void net_write_be32(uint8_t *data, uint32_t value) {
  data[0] = (uint8_t)(value >> 24);
  data[1] = (uint8_t)(value >> 16);
  data[2] = (uint8_t)(value >> 8);
  data[3] = (uint8_t)value;
}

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

struct net_dhcp_lease {
  uint32_t ip;
  uint32_t netmask;
  uint32_t gateway;
  uint32_t dns;
  uint32_t server_id;
  uint32_t lease_time;
};

size_t net_dhcp_build(uint8_t *packet, uint32_t xid, uint8_t message_type,
                      const uint8_t mac[NET_MAC_SIZE], uint32_t ciaddr,
                      uint32_t requested_ip, uint32_t server_id,
                      bool broadcast);
bool net_dhcp_parse(const uint8_t *packet, size_t length, uint32_t xid,
                    struct net_dhcp_lease *lease, uint8_t *message_type);

size_t net_dns_encode_name(uint8_t *buffer, size_t size, const char *name);
size_t net_dns_skip_name(const uint8_t *packet, size_t length, size_t offset);
bool net_dns_name_equals(const uint8_t *packet, size_t length, size_t offset,
                         const char *name);
int net_dns_parse_aaaa_response(const uint8_t *reply, size_t length,
                                uint16_t id, const char *name,
                                struct net_ipv6 *address);
