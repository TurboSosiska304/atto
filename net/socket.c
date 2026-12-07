/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/net.h>
#include <atto/socket.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_MAX_SOCKETS 8
#define NET_SOCKET_QUEUE 4
#define NET_EPHEMERAL_BASE 40000U

static struct net_socket sockets[NET_MAX_SOCKETS];
static struct net_socket *socket_list;

static int socket_index(const struct net_socket *socket) {
  size_t index;

  for (index = 0; index < NET_MAX_SOCKETS; index++) {
    if (&sockets[index] == socket)
      return (int)index;
  }

  return -1;
}

static bool port_in_use(uint16_t port, enum net_socket_kind kind) {
  struct net_socket *cursor;

  for (cursor = socket_list; cursor != NULL; cursor = cursor->next) {
    if (cursor->kind == kind && cursor->local_port == port)
      return true;
  }

  return false;
}

struct net_socket *net_socket_first(void) {
  return socket_list;
}

struct net_socket *net_socket_alloc(int family, int type, int protocol) {
  struct net_socket *socket = NULL;
  size_t index;

  if (family != AF_INET && family != AF_INET6)
    return NULL;
  if (type != SOCK_DGRAM && type != SOCK_STREAM)
    return NULL;

  for (index = 0; index < NET_MAX_SOCKETS; index++) {
    if (!sockets[index].used) {
      socket = &sockets[index];
      break;
    }
  }

  if (socket == NULL)
    return NULL;

  memset(socket, 0, sizeof(*socket));
  socket->used = true;
  socket->family = family;

  if (type == SOCK_DGRAM) {
    if (protocol == IPPROTO_ICMP) {
      if (family != AF_INET) {
        socket->used = false;
        return NULL;
      }
      socket->kind = NET_SOCKET_ICMP;
      socket->icmp_id = (uint16_t)(0x4000U + index);
    } else if (protocol == IPPROTO_ICMPV6) {
      if (family != AF_INET6) {
        socket->used = false;
        return NULL;
      }
      socket->kind = NET_SOCKET_ICMP;
      socket->icmp_id = (uint16_t)(0x4000U + index);
    } else if (protocol == 0 || protocol == IPPROTO_UDP) {
      socket->kind = NET_SOCKET_UDP;
    } else {
      socket->used = false;
      return NULL;
    }
  } else {
    if (family != AF_INET) {
      socket->used = false;
      return NULL;
    }
    if (protocol != 0 && protocol != IPPROTO_TCP) {
      socket->used = false;
      return NULL;
    }
    socket->kind = NET_SOCKET_TCP;
    socket->tcp.state = TCP_CLOSED;
    socket->tcp.recv_window = NET_TCP_WINDOW;
  }

  socket->next = socket_list;
  socket_list = socket;
  return socket;
}

void net_socket_free(struct net_socket *socket) {
  struct net_socket **link;
  unsigned int index;

  if (socket == NULL)
    return;

  if (socket->kind == NET_SOCKET_TCP) {
    /* Best-effort: release TCP state without blocking. Pending connections
     * belong to a listening socket and must not leak when it is closed. */
    socket->tcp.state = TCP_CLOSED;
    socket->tcp.tx_pending = false;
    for (index = 0; index < socket->tcp.pending_count; index++) {
      if (socket->tcp.pending[index] != NULL)
        net_socket_free(socket->tcp.pending[index]);
    }
    socket->tcp.pending_count = 0;
  }

  link = &socket_list;
  while (*link != NULL && *link != socket)
    link = &(*link)->next;
  if (*link == socket)
    *link = socket->next;

  socket->used = false;
}

int net_socket_bind(struct net_socket *socket, int family, const void *address,
                    uint16_t port) {
  if (socket == NULL || !socket->used)
    return -EINVAL;
  if (family != socket->family)
    return -EAFNOSUPPORT;

  if (socket->kind == NET_SOCKET_ICMP) {
    if (family == AF_INET) {
      if (address != NULL)
        memcpy(&socket->local_address, address, sizeof(socket->local_address));
    } else {
      if (address != NULL)
        memcpy(&socket->local_address6, address,
               sizeof(socket->local_address6));
    }
    return 0;
  }

  if (socket->local_port != 0)
    return -EINVAL;

  if (port == 0) {
    int index = socket_index(socket);

    if (index < 0)
      return -EINVAL;
    port = (uint16_t)(NET_EPHEMERAL_BASE + (unsigned int)index);
    while (port_in_use(port, socket->kind))
      port++;
  } else if (port_in_use(port, socket->kind)) {
    return -EADDRINUSE;
  }

  if (family == AF_INET) {
    if (address != NULL)
      memcpy(&socket->local_address, address, sizeof(socket->local_address));
  } else {
    if (address != NULL)
      memcpy(&socket->local_address6, address, sizeof(socket->local_address6));
  }
  socket->local_port = port;
  if (socket->kind == NET_SOCKET_TCP && family == AF_INET) {
    socket->tcp.local_address = socket->local_address;
    socket->tcp.local_port = port;
  }
  return 0;
}

int net_socket_connect(struct net_socket *socket, int family,
                       const void *address, uint16_t port) {
  if (socket == NULL || !socket->used)
    return -EINVAL;
  if (family != socket->family)
    return -EAFNOSUPPORT;

  if (socket->kind == NET_SOCKET_TCP) {
    if (family != AF_INET)
      return -EAFNOSUPPORT;
    if (address == NULL)
      return -EINVAL;
    return net_tcp_connect(socket, *(const uint32_t *)address, port);
  }

  if (family == AF_INET) {
    if (address != NULL)
      memcpy(&socket->remote_address, address, sizeof(socket->remote_address));
  } else {
    if (address != NULL)
      memcpy(&socket->remote_address6, address,
             sizeof(socket->remote_address6));
  }
  socket->remote_port = port;
  socket->connected = true;
  return 0;
}

int net_socket_listen(struct net_socket *socket, int backlog) {
  if (socket == NULL || !socket->used)
    return -EINVAL;
  if (socket->kind != NET_SOCKET_TCP)
    return -EOPNOTSUPP;
  return net_tcp_listen(socket, backlog);
}

struct net_socket *net_socket_accept(struct net_socket *socket, int *family,
                                     void *address, uint16_t *port) {
  uint32_t ipv4 = 0;
  uint16_t port_value = 0;
  struct net_socket *accepted;

  if (socket == NULL || !socket->used || socket->kind != NET_SOCKET_TCP)
    return NULL;
  accepted = net_tcp_accept(socket, &ipv4, &port_value);
  if (accepted == NULL)
    return NULL;
  if (family != NULL)
    *family = AF_INET;
  if (address != NULL)
    memcpy(address, &ipv4, sizeof(ipv4));
  if (port != NULL)
    *port = port_value;
  return accepted;
}

bool net_socket_is_connected(const struct net_socket *socket) {
  if (socket == NULL)
    return false;
  if (socket->kind == NET_SOCKET_TCP)
    return socket->tcp.state == TCP_ESTABLISHED ||
           socket->tcp.state == TCP_CLOSE_WAIT;
  return socket->connected;
}

int net_socket_sendto(struct net_socket *socket, int family,
                      const void *address, uint16_t port, const void *data,
                      size_t length) {
  if (socket == NULL || !socket->used || data == NULL)
    return -EINVAL;
  if (length > NET_MAX_PAYLOAD)
    return -EMSGSIZE;

  if (socket->kind == NET_SOCKET_TCP) {
    (void)family;
    (void)address;
    (void)port;
    return net_tcp_send(socket, data, length);
  }

  if (family == 0)
    family = socket->family;
  if (family != socket->family)
    return -EAFNOSUPPORT;

  if (family == AF_INET) {
    uint32_t destination = socket->remote_address;
    uint16_t destination_port = port != 0 ? port : socket->remote_port;

    if (address != NULL)
      memcpy(&destination, address, sizeof(destination));
    if (destination == 0)
      return -ENOTCONN;
    if (socket->kind != NET_SOCKET_ICMP && destination_port == 0)
      return -ENOTCONN;

    if (socket->kind == NET_SOCKET_UDP) {
      if (socket->local_port == 0) {
        int result =
            net_socket_bind(socket, AF_INET, &socket->local_address, 0);

        if (result < 0)
          return result;
      }
      return net_udp_send(socket->local_address, destination,
                          socket->local_port, destination_port, data, length);
    }

    if (socket->kind == NET_SOCKET_ICMP) {
      socket->icmp_sequence++;
      return net_icmp_send(destination, data, length, socket->icmp_id,
                           socket->icmp_sequence);
    }
  } else {
    struct net_ipv6 destination = socket->remote_address6;
    uint16_t destination_port = port != 0 ? port : socket->remote_port;

    if (address != NULL)
      memcpy(&destination, address, sizeof(destination));
    if (net_ipv6_is_unspecified(&destination))
      return -ENOTCONN;
    if (socket->kind != NET_SOCKET_ICMP && destination_port == 0)
      return -ENOTCONN;

    if (socket->kind == NET_SOCKET_UDP) {
      if (socket->local_port == 0) {
        int result =
            net_socket_bind(socket, AF_INET6, &socket->local_address6, 0);

        if (result < 0)
          return result;
      }
      return net_udp6_send(&socket->local_address6, &destination,
                           socket->local_port, destination_port, data, length);
    }

    if (socket->kind == NET_SOCKET_ICMP) {
      socket->icmp_sequence++;
      return net_icmpv6_send_echo(&destination, data, length, socket->icmp_id,
                                  socket->icmp_sequence);
    }
  }

  return -EOPNOTSUPP;
}

int net_socket_recvfrom(struct net_socket *socket, void *data, size_t length,
                        int *family, void *address, uint16_t *port) {
  struct net_datagram *datagram;
  size_t copy_length;

  if (socket == NULL || !socket->used)
    return -EINVAL;

  if (socket->kind == NET_SOCKET_TCP) {
    int result = net_tcp_recv(socket, data, length);

    if (result >= 0) {
      if (family != NULL)
        *family = AF_INET;
      if (address != NULL)
        memcpy(address, &socket->tcp.remote_address,
               sizeof(socket->tcp.remote_address));
      if (port != NULL)
        *port = socket->tcp.remote_port;
    }
    return result;
  }

  net_poll();

  if (socket->count == 0)
    return -EAGAIN;

  datagram = &socket->queue[socket->head];
  copy_length = datagram->length;
  if (copy_length > length)
    copy_length = length;
  if (copy_length != 0)
    memcpy(data, datagram->data, copy_length);
  if (family != NULL)
    *family = datagram->family;
  if (address != NULL) {
    if (datagram->family == AF_INET6)
      memcpy(address, &datagram->address6, sizeof(datagram->address6));
    else
      memcpy(address, &datagram->address, sizeof(datagram->address));
  }
  if (port != NULL)
    *port = datagram->port;

  socket->head = (socket->head + 1U) % NET_SOCKET_QUEUE;
  socket->count--;
  return (int)copy_length;
}

int net_socket_close(struct net_socket *socket) {
  if (socket == NULL || !socket->used)
    return -EINVAL;
  if (socket->kind == NET_SOCKET_TCP)
    return net_tcp_close(socket);
  return 0;
}

struct net_socket *net_socket_find_tcp_listener(uint16_t port,
                                                uint32_t local_address) {
  struct net_socket *cursor;

  for (cursor = socket_list; cursor != NULL; cursor = cursor->next) {
    if (cursor->kind != NET_SOCKET_TCP || cursor->tcp.state != TCP_LISTEN)
      continue;
    if (cursor->tcp.local_port != port)
      continue;
    if (cursor->tcp.local_address != 0 &&
        cursor->tcp.local_address != local_address)
      continue;
    return cursor;
  }

  return NULL;
}

struct net_socket *net_socket_find_tcp(uint32_t local_address,
                                       uint16_t local_port,
                                       uint32_t remote_address,
                                       uint16_t remote_port) {
  struct net_socket *cursor;

  for (cursor = socket_list; cursor != NULL; cursor = cursor->next) {
    if (cursor->kind != NET_SOCKET_TCP)
      continue;
    if (cursor->tcp.local_port != local_port ||
        cursor->tcp.remote_port != remote_port)
      continue;
    if (cursor->tcp.remote_address != remote_address)
      continue;
    if (cursor->tcp.local_address != 0 &&
        cursor->tcp.local_address != local_address)
      continue;
    return cursor;
  }

  return NULL;
}

void net_udp_receive(uint32_t source, uint32_t destination,
                     uint16_t source_port, uint16_t destination_port,
                     const uint8_t *data, size_t length) {
  struct net_socket *socket;

  for (socket = socket_list; socket != NULL; socket = socket->next) {
    struct net_datagram *datagram;
    size_t copy_length;

    if (socket->kind != NET_SOCKET_UDP || socket->family != AF_INET ||
        socket->local_port != destination_port)
      continue;
    if (socket->local_address != 0 && socket->local_address != destination)
      continue;
    if (socket->count >= NET_SOCKET_QUEUE)
      return;

    datagram = &socket->queue[socket->tail];
    copy_length = length;
    if (copy_length > NET_MAX_PAYLOAD)
      copy_length = NET_MAX_PAYLOAD;
    datagram->family = AF_INET;
    datagram->address = source;
    datagram->port = source_port;
    datagram->length = copy_length;
    if (copy_length != 0)
      memcpy(datagram->data, data, copy_length);

    socket->tail = (socket->tail + 1U) % NET_SOCKET_QUEUE;
    socket->count++;
    return;
  }
}

void net_icmp_receive(uint32_t source, const uint8_t *packet, size_t length) {
  uint16_t identifier;
  struct net_socket *socket;

  if (packet == NULL || length < NET_ICMP_HEADER)
    return;

  identifier = net_read_be16(packet + 4);

  for (socket = socket_list; socket != NULL; socket = socket->next) {
    struct net_datagram *datagram;
    size_t copy_length;

    if (socket->kind != NET_SOCKET_ICMP || socket->family != AF_INET ||
        socket->icmp_id != identifier)
      continue;
    if (socket->count >= NET_SOCKET_QUEUE)
      return;

    datagram = &socket->queue[socket->tail];
    copy_length = length - NET_ICMP_HEADER;
    if (copy_length > NET_MAX_PAYLOAD)
      copy_length = NET_MAX_PAYLOAD;
    datagram->family = AF_INET;
    datagram->address = source;
    datagram->port = 0;
    datagram->length = copy_length;
    if (copy_length != 0)
      memcpy(datagram->data, packet + NET_ICMP_HEADER, copy_length);

    socket->tail = (socket->tail + 1U) % NET_SOCKET_QUEUE;
    socket->count++;
    return;
  }
}

void net_udp6_receive(const struct net_ipv6 *source,
                      const struct net_ipv6 *destination, uint16_t source_port,
                      uint16_t destination_port, const uint8_t *data,
                      size_t length) {
  struct net_socket *socket;

  (void)destination;

  for (socket = socket_list; socket != NULL; socket = socket->next) {
    struct net_datagram *datagram;
    size_t copy_length;

    if (socket->kind != NET_SOCKET_UDP || socket->family != AF_INET6 ||
        socket->local_port != destination_port)
      continue;
    if (!net_ipv6_is_unspecified(&socket->local_address6) &&
        !net_ipv6_equal(&socket->local_address6, destination))
      continue;
    if (socket->count >= NET_SOCKET_QUEUE)
      return;

    datagram = &socket->queue[socket->tail];
    copy_length = length;
    if (copy_length > NET_MAX_PAYLOAD)
      copy_length = NET_MAX_PAYLOAD;
    datagram->family = AF_INET6;
    datagram->address6 = *source;
    datagram->port = source_port;
    datagram->length = copy_length;
    if (copy_length != 0)
      memcpy(datagram->data, data, copy_length);

    socket->tail = (socket->tail + 1U) % NET_SOCKET_QUEUE;
    socket->count++;
    return;
  }
}

void net_icmpv6_receive(const struct net_ipv6 *source, const uint8_t *packet,
                        size_t length) {
  uint16_t identifier;
  struct net_socket *socket;

  if (source == NULL || packet == NULL || length < NET_ICMPV6_HEADER)
    return;

  identifier = net_read_be16(packet + 4);

  for (socket = socket_list; socket != NULL; socket = socket->next) {
    struct net_datagram *datagram;
    size_t copy_length;

    if (socket->kind != NET_SOCKET_ICMP || socket->family != AF_INET6 ||
        socket->icmp_id != identifier)
      continue;
    if (socket->count >= NET_SOCKET_QUEUE)
      return;

    datagram = &socket->queue[socket->tail];
    copy_length = length - NET_ICMPV6_HEADER;
    if (copy_length > NET_MAX_PAYLOAD)
      copy_length = NET_MAX_PAYLOAD;
    datagram->family = AF_INET6;
    datagram->address6 = *source;
    datagram->port = 0;
    datagram->length = copy_length;
    if (copy_length != 0)
      memcpy(datagram->data, packet + NET_ICMPV6_HEADER, copy_length);

    socket->tail = (socket->tail + 1U) % NET_SOCKET_QUEUE;
    socket->count++;
    return;
  }
}
