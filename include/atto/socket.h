/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AF_INET 2
#define AF_INET6 10

#define SOCK_STREAM 1
#define SOCK_DGRAM 2

#define IPPROTO_ICMP 1
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define IPPROTO_ICMPV6 58

struct sockaddr_in {
  uint16_t sin_family;
  uint16_t sin_port; /* network byte order */
  uint32_t sin_addr; /* network byte order, stored as NET_IPV4(...) */
  uint8_t sin_zero[8];
};

struct sockaddr_in6 {
  uint16_t sin6_family;
  uint16_t sin6_port;     /* network byte order */
  uint32_t sin6_flowinfo; /* zero */
  uint8_t sin6_addr[16];
  uint32_t sin6_scope_id; /* zero */
};

struct net_socket;

struct net_socket *net_socket_alloc(int family, int type, int protocol);
void net_socket_free(struct net_socket *socket);
int net_socket_bind(struct net_socket *socket, int family, const void *address,
                    uint16_t port);
int net_socket_connect(struct net_socket *socket, int family,
                       const void *address, uint16_t port);
int net_socket_listen(struct net_socket *socket, int backlog);
struct net_socket *net_socket_accept(struct net_socket *socket, int *family,
                                     void *address, uint16_t *port);
int net_socket_sendto(struct net_socket *socket, int family,
                      const void *address, uint16_t port, const void *data,
                      size_t length);
int net_socket_recvfrom(struct net_socket *socket, void *data, size_t length,
                        int *family, void *address, uint16_t *port);
bool net_socket_is_connected(const struct net_socket *socket);
int net_socket_close(struct net_socket *socket);
