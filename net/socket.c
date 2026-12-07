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

enum net_socket_type {
  NET_SOCKET_UDP = 1,
  NET_SOCKET_ICMP = 2,
};

struct net_datagram {
  uint32_t address;
  uint16_t port;
  size_t length;
  uint8_t data[NET_MAX_PAYLOAD];
};

struct net_socket {
  bool used;
  enum net_socket_type type;
  uint32_t local_address;
  uint16_t local_port;
  uint32_t remote_address;
  uint16_t remote_port;
  bool connected;
  uint16_t icmp_id;
  uint16_t icmp_sequence;
  unsigned int head;
  unsigned int tail;
  unsigned int count;
  struct net_datagram queue[NET_SOCKET_QUEUE];
  struct net_socket *next;
};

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

static bool port_in_use(uint16_t port) {
  struct net_socket *cursor;

  for (cursor = socket_list; cursor != NULL; cursor = cursor->next) {
    if (cursor->type == NET_SOCKET_UDP && cursor->local_port == port)
      return true;
  }

  return false;
}

struct net_socket *net_socket_alloc(int type, int protocol) {
  struct net_socket *socket = NULL;
  size_t index;

  if (type != SOCK_DGRAM)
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
  if (protocol == IPPROTO_ICMP) {
    socket->type = NET_SOCKET_ICMP;
    socket->icmp_id = (uint16_t)(0x4000U + index);
  } else if (protocol == 0 || protocol == IPPROTO_UDP) {
    socket->type = NET_SOCKET_UDP;
  } else {
    socket->used = false;
    return NULL;
  }

  socket->next = socket_list;
  socket_list = socket;
  return socket;
}

void net_socket_free(struct net_socket *socket) {
  struct net_socket **link;

  if (socket == NULL)
    return;

  link = &socket_list;
  while (*link != NULL && *link != socket)
    link = &(*link)->next;
  if (*link == socket)
    *link = socket->next;

  socket->used = false;
}

int net_socket_bind(struct net_socket *socket, uint32_t address,
                    uint16_t port) {
  if (socket == NULL || !socket->used)
    return -EINVAL;

  if (socket->type == NET_SOCKET_ICMP) {
    socket->local_address = address;
    return 0;
  }

  if (socket->local_port != 0)
    return -EINVAL;

  if (port == 0) {
    int index = socket_index(socket);

    if (index < 0)
      return -EINVAL;
    port = (uint16_t)(NET_EPHEMERAL_BASE + (unsigned int)index);
    while (port_in_use(port))
      port++;
  } else if (port_in_use(port)) {
    return -EADDRINUSE;
  }

  socket->local_address = address;
  socket->local_port = port;
  return 0;
}

int net_socket_connect(struct net_socket *socket, uint32_t address,
                       uint16_t port) {
  if (socket == NULL || !socket->used)
    return -EINVAL;

  socket->remote_address = address;
  socket->remote_port = port;
  socket->connected = true;
  return 0;
}

bool net_socket_is_connected(const struct net_socket *socket) {
  return socket != NULL && socket->connected;
}

int net_socket_sendto(struct net_socket *socket, uint32_t address,
                      uint16_t port, const void *data, size_t length) {
  uint32_t destination;
  uint16_t destination_port;

  if (socket == NULL || !socket->used || data == NULL)
    return -EINVAL;
  if (length > NET_MAX_PAYLOAD)
    return -EMSGSIZE;

  destination = address != 0 ? address : socket->remote_address;
  destination_port = port != 0 ? port : socket->remote_port;
  if (destination == 0)
    return -ENOTCONN;
  if (socket->type != NET_SOCKET_ICMP && destination_port == 0)
    return -ENOTCONN;

  if (socket->type == NET_SOCKET_UDP) {
    if (socket->local_port == 0) {
      int result = net_socket_bind(socket, 0, 0);

      if (result < 0)
        return result;
    }
    return net_udp_send(socket->local_address, destination, socket->local_port,
                        destination_port, data, length);
  }

  if (socket->type == NET_SOCKET_ICMP) {
    socket->icmp_sequence++;
    return net_icmp_send(destination, data, length, socket->icmp_id,
                         socket->icmp_sequence);
  }

  return -EOPNOTSUPP;
}

int net_socket_recvfrom(struct net_socket *socket, void *data, size_t length,
                        uint32_t *address, uint16_t *port) {
  struct net_datagram *datagram;
  size_t copy_length;

  if (socket == NULL || !socket->used)
    return -EINVAL;

  net_poll();

  if (socket->count == 0)
    return -EAGAIN;

  datagram = &socket->queue[socket->head];
  copy_length = datagram->length;
  if (copy_length > length)
    copy_length = length;
  if (copy_length != 0)
    memcpy(data, datagram->data, copy_length);
  if (address != NULL)
    *address = datagram->address;
  if (port != NULL)
    *port = datagram->port;

  socket->head = (socket->head + 1U) % NET_SOCKET_QUEUE;
  socket->count--;
  return (int)copy_length;
}

void net_udp_receive(uint32_t source, uint32_t destination,
                     uint16_t source_port, uint16_t destination_port,
                     const uint8_t *data, size_t length) {
  struct net_socket *socket;

  for (socket = socket_list; socket != NULL; socket = socket->next) {
    struct net_datagram *datagram;
    size_t copy_length;

    if (socket->type != NET_SOCKET_UDP ||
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

  identifier = net_ntohs(net_read_be16(packet + 4));

  for (socket = socket_list; socket != NULL; socket = socket->next) {
    struct net_datagram *datagram;
    size_t copy_length;

    if (socket->type != NET_SOCKET_ICMP || socket->icmp_id != identifier)
      continue;
    if (socket->count >= NET_SOCKET_QUEUE)
      return;

    datagram = &socket->queue[socket->tail];
    copy_length = length - NET_ICMP_HEADER;
    if (copy_length > NET_MAX_PAYLOAD)
      copy_length = NET_MAX_PAYLOAD;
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
