/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/lapic.h>
#include <atto/net.h>
#include <atto/sched.h>
#include <atto/socket.h>
#include <atto/string.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_MAX_SOCKETS 8
#define NET_SOCKET_QUEUE 4
#define NET_EPHEMERAL_BASE 40000U
#define NET_EPHEMERAL_LIMIT 60000U

static struct net_socket sockets[NET_MAX_SOCKETS];
static struct net_socket *socket_list;
static uint16_t next_ephemeral_port = NET_EPHEMERAL_BASE;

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
    if (family != AF_INET && family != AF_INET6) {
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

  wait_queue_init(&socket->wait, "sock");
  socket->nonblock = false;
  socket->reuseaddr = false;
  socket->so_error = 0;
  socket->rcv_timeout_ticks = 0;
  socket->snd_timeout_ticks = 0;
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
    /*
     * Allocate ephemeral ports from a rotating cursor rather than the
     * socket-slot index. Immediate reconnect after close would otherwise
     * reuse the same local port and collide with the peer's TIME_WAIT
     * state (seen with back-to-back HTTPS GETs from one process).
     */
    uint32_t attempts = 0;

    do {
      port = next_ephemeral_port++;
      if (next_ephemeral_port >= NET_EPHEMERAL_LIMIT ||
          next_ephemeral_port < NET_EPHEMERAL_BASE)
        next_ephemeral_port = NET_EPHEMERAL_BASE;
      attempts++;
    } while (port_in_use(port, socket->kind) &&
             attempts < (NET_EPHEMERAL_LIMIT - NET_EPHEMERAL_BASE));
    if (port_in_use(port, socket->kind))
      return -EADDRINUSE;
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
  } else if (socket->kind == NET_SOCKET_TCP && family == AF_INET6) {
    socket->tcp.local_address6 = socket->local_address6;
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
    if (family == AF_INET) {
      if (address == NULL)
        return -EINVAL;
      return net_tcp_connect(socket, *(const uint32_t *)address, port);
    }
    if (family == AF_INET6) {
      if (address == NULL)
        return -EINVAL;
      return net_tcp_connect6(socket, (const struct net_ipv6 *)address, port);
    }
    return -EAFNOSUPPORT;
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
  struct net_ipv6 ipv6;
  uint16_t port_value = 0;
  struct net_socket *accepted;

  if (socket == NULL || !socket->used || socket->kind != NET_SOCKET_TCP)
    return NULL;

  memset(ipv6.bytes, 0, sizeof(ipv6.bytes));
  if (socket->family == AF_INET6)
    accepted = net_tcp_accept6(socket, &ipv6, &port_value);
  else
    accepted = net_tcp_accept(socket, &ipv4, &port_value);
  if (accepted == NULL)
    return NULL;
  if (family != NULL)
    *family = socket->family;
  if (address != NULL) {
    if (socket->family == AF_INET6)
      memcpy(address, &ipv6, sizeof(ipv6));
    else
      memcpy(address, &ipv4, sizeof(ipv4));
  }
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
  if (socket->shut_wr)
    return -EPIPE;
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
  if (socket->shut_rd)
    return 0;

  if (socket->kind == NET_SOCKET_TCP) {
    int result = net_tcp_recv(socket, data, length);

    if (result >= 0) {
      if (family != NULL)
        *family = socket->family;
      if (address != NULL) {
        if (socket->family == AF_INET6)
          memcpy(address, &socket->tcp.remote_address6,
                 sizeof(socket->tcp.remote_address6));
        else
          memcpy(address, &socket->tcp.remote_address,
                 sizeof(socket->tcp.remote_address));
      }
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

int net_socket_shutdown(struct net_socket *socket, int how) {
  if (socket == NULL || !socket->used)
    return -EINVAL;
  if (how != 0 && how != 1 && how != 2)
    return -EINVAL;
  if (how == 0 || how == 2)
    socket->shut_rd = true;
  if (how == 1 || how == 2) {
    socket->shut_wr = true;
    if (socket->kind == NET_SOCKET_TCP)
      (void)net_tcp_close(socket);
  }
  wait_queue_wake_all(&socket->wait);
  return 0;
}

int net_socket_close(struct net_socket *socket) {
  if (socket == NULL || !socket->used)
    return -EINVAL;
  if (socket->kind == NET_SOCKET_TCP) {
    int r = net_tcp_close(socket);
    wait_queue_wake_all(&socket->wait);
    return r;
  }
  wait_queue_wake_all(&socket->wait);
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
    if (cursor->kind != NET_SOCKET_TCP || cursor->family != AF_INET)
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

struct net_socket *net_socket_find_tcp_listener6(uint16_t port,
                                                 const struct net_ipv6 *local) {
  struct net_socket *cursor;

  for (cursor = socket_list; cursor != NULL; cursor = cursor->next) {
    if (cursor->kind != NET_SOCKET_TCP || cursor->family != AF_INET6 ||
        cursor->tcp.state != TCP_LISTEN)
      continue;
    if (cursor->tcp.local_port != port)
      continue;
    if (!net_ipv6_is_unspecified(&cursor->tcp.local_address6) &&
        !net_ipv6_equal(&cursor->tcp.local_address6, local))
      continue;
    return cursor;
  }

  return NULL;
}

struct net_socket *net_socket_find_tcp6(const struct net_ipv6 *local_address,
                                        uint16_t local_port,
                                        const struct net_ipv6 *remote_address,
                                        uint16_t remote_port) {
  struct net_socket *cursor;

  for (cursor = socket_list; cursor != NULL; cursor = cursor->next) {
    if (cursor->kind != NET_SOCKET_TCP || cursor->family != AF_INET6)
      continue;
    if (cursor->tcp.local_port != local_port ||
        cursor->tcp.remote_port != remote_port)
      continue;
    if (!net_ipv6_equal(&cursor->tcp.remote_address6, remote_address))
      continue;
    if (!net_ipv6_is_unspecified(&cursor->tcp.local_address6) &&
        !net_ipv6_equal(&cursor->tcp.local_address6, local_address))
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
    wait_queue_wake_all(&socket->wait);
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
    wait_queue_wake_all(&socket->wait);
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
    wait_queue_wake_all(&socket->wait);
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

int net_socket_set_nonblock(struct net_socket *socket, bool nonblock) {
  if (socket == NULL)
    return -EINVAL;
  socket->nonblock = nonblock;
  return 0;
}

bool net_socket_get_nonblock(const struct net_socket *socket) {
  return socket != NULL && socket->nonblock;
}

int net_socket_setsockopt(struct net_socket *socket, int level, int option,
                          const void *value, size_t length) {
  uint32_t v32 = 0;

  if (socket == NULL || value == NULL)
    return -EINVAL;
  if (level != SOL_SOCKET)
    return -ENOPROTOOPT;

  if (option == SO_RCVTIMEO || option == SO_SNDTIMEO) {
    uint64_t ticks = 0;
    uint64_t sec = 0;
    uint64_t usec = 0;

    if (length == 16) {
      const uint64_t *tv = (const uint64_t *)value;

      sec = tv[0];
      usec = tv[1];
    } else if (length == 8) {
      const uint32_t *tv = (const uint32_t *)value;

      sec = tv[0];
      usec = tv[1];
    } else {
      return -EINVAL;
    }
    ticks = sec * LAPIC_TIMER_HZ + (usec + (1000000U / LAPIC_TIMER_HZ) - 1U) /
                                       (1000000U / LAPIC_TIMER_HZ);
    if (option == SO_RCVTIMEO)
      socket->rcv_timeout_ticks = ticks;
    else
      socket->snd_timeout_ticks = ticks;
    return 0;
  }

  if (length < sizeof(uint32_t))
    return -EINVAL;
  memcpy(&v32, value, sizeof(v32));

  switch (option) {
  case SO_REUSEADDR:
    socket->reuseaddr = v32 != 0;
    return 0;
  case SO_ERROR:
    socket->so_error = (int)v32;
    return 0;
  default:
    return -ENOPROTOOPT;
  }
}

int net_socket_getsockopt(struct net_socket *socket, int level, int option,
                          void *value, size_t *length) {
  uint32_t v32 = 0;

  if (socket == NULL || value == NULL || length == NULL)
    return -EINVAL;
  if (level != SOL_SOCKET)
    return -ENOPROTOOPT;

  if (option == SO_RCVTIMEO || option == SO_SNDTIMEO) {
    uint64_t ticks = option == SO_RCVTIMEO ? socket->rcv_timeout_ticks
                                           : socket->snd_timeout_ticks;
    uint64_t tv[2];

    tv[0] = ticks / LAPIC_TIMER_HZ;
    tv[1] = (ticks % LAPIC_TIMER_HZ) * (1000000U / LAPIC_TIMER_HZ);
    if (*length > sizeof(tv))
      *length = sizeof(tv);
    memcpy(value, tv, *length);
    return 0;
  }

  if (*length < sizeof(uint32_t))
    return -EINVAL;

  switch (option) {
  case SO_REUSEADDR:
    v32 = socket->reuseaddr ? 1U : 0U;
    break;
  case SO_ERROR:
    v32 = (uint32_t)socket->so_error;
    socket->so_error = 0;
    break;
  default:
    return -ENOPROTOOPT;
  }

  memcpy(value, &v32, sizeof(v32));
  *length = sizeof(v32);
  return 0;
}

int net_socket_getsockname(struct net_socket *socket, int *family,
                           void *address, uint16_t *port) {
  if (socket == NULL)
    return -EINVAL;
  if (family != NULL)
    *family = socket->family;
  if (address != NULL) {
    if (socket->family == AF_INET6)
      memcpy(address, &socket->local_address6, 16);
    else
      memcpy(address, &socket->local_address, sizeof(socket->local_address));
  }
  if (port != NULL)
    *port = socket->local_port;
  return 0;
}

int net_socket_getpeername(struct net_socket *socket, int *family,
                           void *address, uint16_t *port) {
  if (socket == NULL)
    return -EINVAL;
  if (socket->kind == NET_SOCKET_TCP && socket->tcp.state != TCP_ESTABLISHED &&
      socket->tcp.state != TCP_CLOSE_WAIT)
    return -ENOTCONN;
  if (family != NULL)
    *family = socket->family;
  if (address != NULL) {
    if (socket->family == AF_INET6)
      memcpy(address, &socket->remote_address6, 16);
    else
      memcpy(address, &socket->remote_address, sizeof(socket->remote_address));
  }
  if (port != NULL)
    *port = socket->remote_port;
  return 0;
}

int net_socket_poll(struct net_socket *socket, uint32_t events,
                    uint32_t *revents) {
  uint32_t out = 0;

  if (socket == NULL || revents == NULL)
    return -EINVAL;

  net_poll();

  if ((events & 0x001U) != 0) {
    if (socket->shut_rd) {
      out |= 0x001U;
    } else if (socket->kind == NET_SOCKET_TCP) {
      if (socket->tcp.state == TCP_LISTEN) {
        if (socket->tcp.pending_count > 0)
          out |= 0x001U;
      } else if (socket->tcp.rx_count > 0 || socket->tcp.fin_received ||
                 socket->tcp.reset || socket->tcp.state == TCP_CLOSE_WAIT ||
                 socket->tcp.state == TCP_CLOSED) {
        out |= 0x001U;
      }
    } else if (socket->count > 0) {
      out |= 0x001U;
    }
  }

  if ((events & 0x004U) != 0) {
    if (socket->shut_wr) {
      out |= 0x004U;
    } else if (socket->kind == NET_SOCKET_TCP) {
      if (socket->tcp.state == TCP_ESTABLISHED ||
          socket->tcp.state == TCP_CLOSE_WAIT || socket->tcp.reset ||
          socket->tcp.state == TCP_CLOSED)
        out |= 0x004U;
    } else {
      out |= 0x004U;
    }
  }

  if (socket->kind == NET_SOCKET_TCP && (socket->tcp.reset || socket->shut_wr))
    out |= 0x0010U;
  if (socket->kind == NET_SOCKET_TCP && socket->tcp.reset)
    out |= 0x008U;

  *revents = out;
  return 0;
}

int net_socket_wait_readable(struct net_socket *socket, uint64_t deadline) {
  uint32_t revents = 0;
  uint64_t start = sched_ticks();

  if (socket == NULL)
    return -EINVAL;

  if (deadline == 0 && socket->rcv_timeout_ticks != 0)
    deadline = start + socket->rcv_timeout_ticks;

  for (;;) {
    (void)net_socket_poll(socket, 0x001U, &revents);
    if (revents != 0)
      return 0;
    if (socket->nonblock)
      return -EAGAIN;
    {
      int r;
      uint64_t tick_deadline = sched_ticks() + 1;

      if (deadline != 0 && deadline < tick_deadline)
        tick_deadline = deadline;
      r = wait_queue_wait(&socket->wait, true, tick_deadline);
      if (r == -ETIMEDOUT && deadline != 0 && sched_ticks() >= deadline)
        return -ETIMEDOUT;
      if (r == -EINTR)
        return -EINTR;
      if (r == -ETIMEDOUT && deadline == 0)
        continue;
    }
  }
}

int net_socket_wait_writable(struct net_socket *socket, uint64_t deadline) {
  uint32_t revents = 0;
  uint64_t start = sched_ticks();

  if (socket == NULL)
    return -EINVAL;

  if (deadline == 0 && socket->snd_timeout_ticks != 0)
    deadline = start + socket->snd_timeout_ticks;

  for (;;) {
    (void)net_socket_poll(socket, 0x004U, &revents);
    if (revents != 0)
      return 0;
    if (socket->nonblock)
      return -EAGAIN;
    {
      int r;
      uint64_t tick_deadline = sched_ticks() + 1;

      if (deadline != 0 && deadline < tick_deadline)
        tick_deadline = deadline;
      r = wait_queue_wait(&socket->wait, true, tick_deadline);
      if (r == -ETIMEDOUT && deadline != 0 && sched_ticks() >= deadline)
        return -ETIMEDOUT;
      if (r == -EINTR)
        return -EINTR;
      if (r == -ETIMEDOUT && deadline == 0)
        continue;
    }
  }
}
