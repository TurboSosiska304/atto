/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/lapic.h>
#include <atto/net.h>
#include <atto/sched.h>
#include <atto/socket.h>
#include <atto/string.h>
#include <atto/wait.h>

#include "net_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static uint32_t tcp_initial_seq = 1;
static bool tcp_ticking;

static uint32_t tcp_ticks(void) {
  return (uint32_t)lapic_timer_ticks();
}

static bool tcp_seq_after(uint32_t a, uint32_t b) {
  return (int32_t)(a - b) > 0;
}

static uint16_t tcp_checksum_v4(uint32_t source, uint32_t destination,
                                const uint8_t *segment, size_t length) {
  uint8_t pseudo[12];
  uint32_t sum = 0;
  size_t index;

  memcpy(pseudo + 0, &source, 4);
  memcpy(pseudo + 4, &destination, 4);
  pseudo[8] = 0;
  pseudo[9] = NET_IPPROTO_TCP;
  net_write_be16(pseudo + 10, (uint16_t)length);

  for (index = 0; index + 1 < sizeof(pseudo); index += 2)
    sum += ((uint16_t)pseudo[index] << 8) | pseudo[index + 1];
  for (index = 0; index + 1 < length; index += 2)
    sum += ((uint16_t)segment[index] << 8) | segment[index + 1];
  if (index < length)
    sum += (uint16_t)segment[index] << 8;

  while ((sum >> 16) != 0)
    sum = (sum & 0xffffU) + (sum >> 16);

  return (uint16_t)~sum;
}

static uint16_t tcp_checksum6(const struct net_ipv6 *source,
                              const struct net_ipv6 *destination,
                              const uint8_t *segment, size_t length) {
  return net_ipv6_upper_checksum(source, destination, NET_IPPROTO_TCP, segment,
                                 length);
}

static void tcp_poll_wait(struct net_socket *socket) {
  uint64_t deadline = sched_ticks() + 1;

  net_poll();
  if (socket != NULL)
    (void)wait_queue_wait(&socket->wait, true, deadline);
  else {
    cpu_enable_interrupts();
    cpu_wait_for_interrupt();
    cpu_disable_interrupts();
  }
}

static int tcp_send_segment(struct net_socket *socket, uint8_t flags,
                            const void *data, size_t length, uint32_t seq,
                            uint32_t ack, bool with_mss) {
  uint8_t packet[NET_MAX_FRAME];
  size_t header = NET_TCP_HEADER;
  size_t total;
  int tries;

  if (length > NET_MAX_PAYLOAD - NET_TCP_HEADER - 4)
    return -EMSGSIZE;

  memset(packet, 0, sizeof(packet));
  net_write_be16(packet + 0, socket->tcp.local_port);
  net_write_be16(packet + 2, socket->tcp.remote_port);
  net_write_be32(packet + 4, seq);
  net_write_be32(packet + 8, ack);
  packet[13] = flags;
  net_write_be16(packet + 14, socket->tcp.recv_window);
  net_write_be16(packet + 16, 0);
  net_write_be16(packet + 18, 0);

  if (with_mss) {
    packet[20] = 2;
    packet[21] = 4;
    net_write_be16(packet + 22, NET_TCP_MSS);
    header = NET_TCP_HEADER + 4;
  }

  packet[12] = (uint8_t)((header / 4U) << 4);

  if (length != 0 && data != NULL)
    memcpy(packet + header, data, length);

  total = header + length;
  if (socket->family == AF_INET6) {
    net_write_be16(packet + 16,
                   tcp_checksum6(&socket->tcp.local_address6,
                                 &socket->tcp.remote_address6, packet, total));
  } else {
    net_write_be16(packet + 16,
                   tcp_checksum_v4(socket->tcp.local_address,
                                   socket->tcp.remote_address, packet, total));
  }

  for (tries = 0; tries < 20; tries++) {
    int result;

    if (socket->family == AF_INET6) {
      if (net_ipv6_is_loopback(&socket->tcp.remote_address6)) {
        result = net_send_ipv6(&socket->tcp.remote_address6, NET_IPPROTO_TCP,
                               packet, total);
      } else {
        struct net_device *device = net_default();

        if (device == NULL)
          result = -ENETUNREACH;
        else
          result = net_send_ipv6_from(device, &socket->tcp.local_address6,
                                      &socket->tcp.remote_address6,
                                      NET_IPPROTO_TCP, packet, total);
      }
    } else {
      result = net_send_ipv4(socket->tcp.remote_address, NET_IPPROTO_TCP,
                             packet, total);
    }

    if (result != -EAGAIN)
      return result;
    if (tcp_ticking)
      return -EAGAIN;
    tcp_poll_wait(NULL);
  }

  return -EAGAIN;
}

static void tcp_send_reset(uint32_t local_address, uint16_t local_port,
                           uint32_t remote_address, uint16_t remote_port,
                           uint32_t seq, uint32_t ack, uint8_t flags) {
  struct net_socket tmp;

  memset(&tmp, 0, sizeof(tmp));
  tmp.family = AF_INET;
  tmp.tcp.local_address = local_address;
  tmp.tcp.local_port = local_port;
  tmp.tcp.remote_address = remote_address;
  tmp.tcp.remote_port = remote_port;
  tmp.tcp.recv_window = 0;

  if ((flags & TCP_FLAG_ACK) != 0)
    (void)tcp_send_segment(&tmp, TCP_FLAG_RST, NULL, 0, ack, 0, false);
  else
    (void)tcp_send_segment(&tmp, TCP_FLAG_RST | TCP_FLAG_ACK, NULL, 0, 0,
                           seq + 1, false);
}

static void tcp_send_reset6(const struct net_ipv6 *local_address,
                            uint16_t local_port,
                            const struct net_ipv6 *remote_address,
                            uint16_t remote_port, uint32_t seq, uint32_t ack,
                            uint8_t flags) {
  struct net_socket tmp;

  memset(&tmp, 0, sizeof(tmp));
  tmp.family = AF_INET6;
  tmp.tcp.local_address6 = *local_address;
  tmp.tcp.local_port = local_port;
  tmp.tcp.remote_address6 = *remote_address;
  tmp.tcp.remote_port = remote_port;
  tmp.tcp.recv_window = 0;

  if ((flags & TCP_FLAG_ACK) != 0)
    (void)tcp_send_segment(&tmp, TCP_FLAG_RST, NULL, 0, ack, 0, false);
  else
    (void)tcp_send_segment(&tmp, TCP_FLAG_RST | TCP_FLAG_ACK, NULL, 0, 0,
                           seq + 1, false);
}

static void tcp_arm_retransmit(struct net_socket *socket, uint8_t flags,
                               const void *data, size_t length, uint32_t seq,
                               bool with_mss) {
  socket->tcp.tx_len = length;
  if (length != 0 && data != NULL)
    memcpy(socket->tcp.tx, data, length);
  socket->tcp.tx_seq = seq;
  socket->tcp.tx_flags = flags;
  socket->tcp.tx_with_mss = with_mss;
  socket->tcp.tx_pending = true;
  socket->tcp.tx_ticks = tcp_ticks();
  socket->tcp.tx_retries = 0;
}

static void tcp_clear_retransmit(struct net_socket *socket) {
  socket->tcp.tx_pending = false;
  socket->tcp.tx_len = 0;
  socket->tcp.tx_flags = 0;
  socket->tcp.tx_with_mss = false;
  socket->tcp.tx_retries = 0;
  wait_queue_wake_all(&socket->wait);
}

static int tcp_send_control(struct net_socket *socket, uint8_t flags,
                            bool with_mss) {
  uint32_t seq = socket->tcp.snd_nxt;
  int result;

  result = tcp_send_segment(socket, flags, NULL, 0, seq, socket->tcp.rcv_nxt,
                            with_mss);
  if (result < 0)
    return result;

  if ((flags & (TCP_FLAG_SYN | TCP_FLAG_FIN)) != 0) {
    tcp_arm_retransmit(socket, flags, NULL, 0, seq, with_mss);
    socket->tcp.snd_nxt = seq + 1;
  }
  return 0;
}

static void tcp_queue_rx(struct net_socket *socket, const uint8_t *data,
                         size_t length) {
  size_t index;
  size_t queued = 0;

  for (index = 0; index < length && socket->tcp.rx_count < NET_TCP_RX_SIZE;
       index++) {
    socket->tcp.rx[socket->tcp.rx_tail] = data[index];
    socket->tcp.rx_tail = (socket->tcp.rx_tail + 1U) % NET_TCP_RX_SIZE;
    socket->tcp.rx_count++;
    queued++;
  }
  if (queued != 0)
    wait_queue_wake_all(&socket->wait);
}

static struct net_socket *
tcp_alloc_connection(struct net_socket *listener, uint32_t source,
                     uint16_t source_port, uint32_t destination,
                     uint16_t destination_port, uint32_t seq) {
  struct net_socket *socket =
      net_socket_alloc(AF_INET, SOCK_STREAM, IPPROTO_TCP);

  if (socket == NULL)
    return NULL;

  socket->tcp.state = TCP_SYN_RECEIVED;
  socket->tcp.local_address = destination;
  socket->tcp.local_port = destination_port;
  socket->tcp.remote_address = source;
  socket->tcp.remote_port = source_port;
  socket->tcp.rcv_nxt = seq + 1;
  socket->tcp.snd_nxt = tcp_initial_seq++;
  socket->tcp.snd_una = socket->tcp.snd_nxt;
  socket->tcp.recv_window = NET_TCP_WINDOW;
  socket->local_address = destination;
  socket->local_port = destination_port;
  socket->remote_address = source;
  socket->remote_port = source_port;
  socket->connected = true;
  (void)listener;
  return socket;
}

static struct net_socket *
tcp_alloc_connection6(struct net_socket *listener,
                      const struct net_ipv6 *source, uint16_t source_port,
                      const struct net_ipv6 *destination,
                      uint16_t destination_port, uint32_t seq) {
  struct net_socket *socket =
      net_socket_alloc(AF_INET6, SOCK_STREAM, IPPROTO_TCP);

  if (socket == NULL)
    return NULL;

  socket->tcp.state = TCP_SYN_RECEIVED;
  socket->tcp.local_address6 = *destination;
  socket->tcp.local_port = destination_port;
  socket->tcp.remote_address6 = *source;
  socket->tcp.remote_port = source_port;
  socket->tcp.rcv_nxt = seq + 1;
  socket->tcp.snd_nxt = tcp_initial_seq++;
  socket->tcp.snd_una = socket->tcp.snd_nxt;
  socket->tcp.recv_window = NET_TCP_WINDOW;
  socket->local_address6 = *destination;
  socket->local_port = destination_port;
  socket->remote_address6 = *source;
  socket->remote_port = source_port;
  socket->connected = true;
  (void)listener;
  return socket;
}

static void tcp_accept_queue(struct net_socket *listener,
                             struct net_socket *socket) {
  if (listener->tcp.pending_count >= listener->tcp.backlog ||
      listener->tcp.pending_count >= NET_TCP_BACKLOG) {
    net_socket_free(socket);
    return;
  }

  listener->tcp.pending[listener->tcp.pending_count++] = socket;
  wait_queue_wake_all(&listener->wait);
}

static bool tcp_pending_remove(struct net_socket *listener,
                               struct net_socket *socket) {
  unsigned int index;

  for (index = 0; index < listener->tcp.pending_count; index++) {
    if (listener->tcp.pending[index] == socket) {
      for (; index + 1 < listener->tcp.pending_count; index++)
        listener->tcp.pending[index] = listener->tcp.pending[index + 1];
      listener->tcp.pending_count--;
      return true;
    }
  }
  return false;
}

static void tcp_abort(struct net_socket *socket) {
  socket->tcp.state = TCP_CLOSED;
  socket->tcp.reset = true;
  socket->tcp.tx_pending = false;
  wait_queue_wake_all(&socket->wait);
}

static void tcp_handle_syn(struct net_socket *listener, uint32_t source,
                           uint32_t destination, uint16_t source_port,
                           uint16_t destination_port, uint32_t seq) {
  struct net_socket *conn;

  conn = tcp_alloc_connection(listener, source, source_port, destination,
                              destination_port, seq);
  if (conn == NULL)
    return;

  if (tcp_send_control(conn, TCP_FLAG_SYN | TCP_FLAG_ACK, true) < 0) {
    net_socket_free(conn);
    return;
  }

  tcp_accept_queue(listener, conn);
}

static void tcp_handle_syn6(struct net_socket *listener,
                            const struct net_ipv6 *source,
                            const struct net_ipv6 *destination,
                            uint16_t source_port, uint16_t destination_port,
                            uint32_t seq) {
  struct net_socket *conn;

  conn = tcp_alloc_connection6(listener, source, source_port, destination,
                               destination_port, seq);
  if (conn == NULL)
    return;

  if (tcp_send_control(conn, TCP_FLAG_SYN | TCP_FLAG_ACK, true) < 0) {
    net_socket_free(conn);
    return;
  }

  tcp_accept_queue(listener, conn);
}

static void tcp_process_segment(struct net_socket *socket, uint32_t source,
                                uint32_t destination, uint16_t source_port,
                                uint16_t destination_port,
                                const uint8_t *segment, size_t length) {
  uint16_t data_offset;
  uint8_t flags;
  uint32_t seq;
  uint32_t ack;
  size_t header_len;
  const uint8_t *payload;
  size_t payload_len;
  uint32_t ack_end;

  (void)source;
  (void)destination;
  (void)source_port;
  (void)destination_port;

  if (length < NET_TCP_HEADER)
    return;

  data_offset = (uint16_t)((segment[12] >> 4) * 4U);
  if (data_offset < NET_TCP_HEADER || data_offset > length)
    return;

  flags = segment[13];
  seq = net_read_be32(segment + 4);
  ack = net_read_be32(segment + 8);
  header_len = data_offset;
  payload = segment + header_len;
  payload_len = length - header_len;

  if ((flags & TCP_FLAG_RST) != 0) {
    tcp_abort(socket);
    return;
  }

  switch (socket->tcp.state) {
  case TCP_SYN_SENT:
    if ((flags & (TCP_FLAG_SYN | TCP_FLAG_ACK)) ==
        (TCP_FLAG_SYN | TCP_FLAG_ACK)) {
      if (ack != socket->tcp.snd_nxt)
        return;
      socket->tcp.rcv_nxt = seq + 1;
      socket->tcp.snd_una = ack;
      tcp_clear_retransmit(&*socket);
      socket->tcp.state = TCP_ESTABLISHED;
      (void)tcp_send_segment(socket, TCP_FLAG_ACK, NULL, 0, socket->tcp.snd_nxt,
                             socket->tcp.rcv_nxt, false);
      wait_queue_wake_all(&socket->wait);
    } else if ((flags & TCP_FLAG_SYN) != 0) {
      /* Simultaneous open not supported; ignore. */
      return;
    }
    break;

  case TCP_SYN_RECEIVED:
    if ((flags & TCP_FLAG_ACK) != 0) {
      if (ack == socket->tcp.snd_nxt) {
        socket->tcp.snd_una = ack;
        tcp_clear_retransmit(socket);
        socket->tcp.state = TCP_ESTABLISHED;
        /* Listener will observe this on accept scan. */
      }
    }
    if ((flags & TCP_FLAG_FIN) != 0 && seq == socket->tcp.rcv_nxt) {
      socket->tcp.rcv_nxt = seq + 1;
      socket->tcp.fin_received = true;
      (void)tcp_send_segment(socket, TCP_FLAG_ACK, NULL, 0, socket->tcp.snd_nxt,
                             socket->tcp.rcv_nxt, false);
      socket->tcp.state = TCP_CLOSE_WAIT;
    }
    break;

  case TCP_ESTABLISHED:
  case TCP_FIN_WAIT_1:
  case TCP_FIN_WAIT_2:
  case TCP_CLOSE_WAIT:
  case TCP_LAST_ACK:
    if ((flags & TCP_FLAG_ACK) != 0) {
      ack_end = socket->tcp.snd_nxt;
      if (tcp_seq_after(ack, socket->tcp.snd_una) ||
          ack == socket->tcp.snd_una) {
        if (!tcp_seq_after(ack, ack_end))
          socket->tcp.snd_una = ack;
      }

      if (socket->tcp.tx_pending) {
        uint32_t tx_end = socket->tcp.tx_seq + (uint32_t)socket->tcp.tx_len;
        uint8_t tflags = socket->tcp.tx_flags;

        if ((tflags & (TCP_FLAG_SYN | TCP_FLAG_FIN)) != 0)
          tx_end = socket->tcp.tx_seq + 1;
        if (ack == tx_end || tcp_seq_after(ack, tx_end)) {
          tcp_clear_retransmit(socket);
          if (socket->tcp.state == TCP_FIN_WAIT_1 && socket->tcp.fin_sent) {
            socket->tcp.state = TCP_FIN_WAIT_2;
          } else if (socket->tcp.state == TCP_LAST_ACK) {
            socket->tcp.state = TCP_CLOSED;
          }
        }
      }
    }

    if (payload_len != 0) {
      if (seq == socket->tcp.rcv_nxt) {
        size_t space = NET_TCP_RX_SIZE - socket->tcp.rx_count;
        size_t copy_len = payload_len;

        if (copy_len > space)
          copy_len = space;
        if (copy_len != 0)
          tcp_queue_rx(socket, payload, copy_len);
        socket->tcp.rcv_nxt += (uint32_t)payload_len;
        (void)tcp_send_segment(socket, TCP_FLAG_ACK, NULL, 0,
                               socket->tcp.snd_nxt, socket->tcp.rcv_nxt, false);
      } else {
        /* Out of order: send duplicate ACK. */
        (void)tcp_send_segment(socket, TCP_FLAG_ACK, NULL, 0,
                               socket->tcp.snd_nxt, socket->tcp.rcv_nxt, false);
      }
    }

    if ((flags & TCP_FLAG_FIN) != 0 && seq == socket->tcp.rcv_nxt) {
      socket->tcp.rcv_nxt = seq + 1;
      socket->tcp.fin_received = true;
      (void)tcp_send_segment(socket, TCP_FLAG_ACK, NULL, 0, socket->tcp.snd_nxt,
                             socket->tcp.rcv_nxt, false);

      if (socket->tcp.state == TCP_ESTABLISHED) {
        socket->tcp.state = TCP_CLOSE_WAIT;
      } else if (socket->tcp.state == TCP_FIN_WAIT_1) {
        if (!socket->tcp.tx_pending) {
          socket->tcp.state = TCP_TIME_WAIT;
          socket->tcp.time_wait_ticks = tcp_ticks();
        } else {
          /* FIN and ACK of our FIN may arrive together; wait for ACK. */
          socket->tcp.state = TCP_CLOSING;
        }
      } else if (socket->tcp.state == TCP_FIN_WAIT_2) {
        socket->tcp.state = TCP_TIME_WAIT;
        socket->tcp.time_wait_ticks = tcp_ticks();
      }
    }

    if (socket->tcp.state == TCP_CLOSING && !socket->tcp.tx_pending) {
      socket->tcp.state = TCP_TIME_WAIT;
      socket->tcp.time_wait_ticks = tcp_ticks();
    }
    break;

  case TCP_TIME_WAIT:
    if ((flags & TCP_FLAG_FIN) != 0) {
      (void)tcp_send_segment(socket, TCP_FLAG_ACK, NULL, 0, socket->tcp.snd_nxt,
                             socket->tcp.rcv_nxt, false);
    }
    break;

  case TCP_LISTEN:
  case TCP_CLOSED:
  default:
    break;
  }
}

void net_tcp_input(uint32_t source, uint32_t destination, const uint8_t *packet,
                   size_t length) {
  uint16_t source_port;
  uint16_t destination_port;
  uint32_t seq;
  uint8_t flags;
  uint16_t checksum;
  uint8_t segment[NET_MAX_FRAME];
  struct net_socket *socket;
  struct net_socket *listener;

  if (packet == NULL || length < NET_TCP_HEADER || length > NET_MAX_FRAME)
    return;

  memcpy(segment, packet, length);
  checksum = net_read_be16(segment + 16);
  net_write_be16(segment + 16, 0);
  if (tcp_checksum_v4(source, destination, segment, length) != checksum)
    return;
  net_write_be16(segment + 16, checksum);

  source_port = net_read_be16(packet + 0);
  destination_port = net_read_be16(packet + 2);
  seq = net_read_be32(packet + 4);
  flags = packet[13];

  socket =
      net_socket_find_tcp(destination, destination_port, source, source_port);
  if (socket != NULL) {
    tcp_process_segment(socket, source, destination, source_port,
                        destination_port, packet, length);
    return;
  }

  listener = net_socket_find_tcp_listener(destination_port, destination);
  if (listener != NULL) {
    if ((flags & TCP_FLAG_SYN) != 0 && (flags & TCP_FLAG_ACK) == 0) {
      tcp_handle_syn(listener, source, destination, source_port,
                     destination_port, seq);
      return;
    }
  }

  if ((flags & TCP_FLAG_RST) == 0)
    tcp_send_reset(destination, destination_port, source, source_port, seq,
                   net_read_be32(packet + 8), flags);
}

void net_tcp_input6(const struct net_ipv6 *source,
                    const struct net_ipv6 *destination, const uint8_t *packet,
                    size_t length) {
  uint16_t source_port;
  uint16_t destination_port;
  uint32_t seq;
  uint8_t flags;
  uint16_t checksum;
  uint8_t segment[NET_MAX_FRAME];
  struct net_socket *socket;
  struct net_socket *listener;

  if (source == NULL || destination == NULL || packet == NULL ||
      length < NET_TCP_HEADER || length > NET_MAX_FRAME)
    return;

  memcpy(segment, packet, length);
  checksum = net_read_be16(segment + 16);
  net_write_be16(segment + 16, 0);
  if (tcp_checksum6(source, destination, segment, length) != checksum)
    return;
  net_write_be16(segment + 16, checksum);

  source_port = net_read_be16(packet + 0);
  destination_port = net_read_be16(packet + 2);
  seq = net_read_be32(packet + 4);
  flags = packet[13];

  socket =
      net_socket_find_tcp6(destination, destination_port, source, source_port);
  if (socket != NULL) {
    tcp_process_segment(socket, 0, 0, source_port, destination_port, packet,
                        length);
    return;
  }

  listener = net_socket_find_tcp_listener6(destination_port, destination);
  if (listener != NULL) {
    if ((flags & TCP_FLAG_SYN) != 0 && (flags & TCP_FLAG_ACK) == 0) {
      tcp_handle_syn6(listener, source, destination, source_port,
                      destination_port, seq);
      return;
    }
  }

  if ((flags & TCP_FLAG_RST) == 0)
    tcp_send_reset6(destination, destination_port, source, source_port, seq,
                    net_read_be32(packet + 8), flags);
}

void net_tcp_notify_error6(const struct net_ipv6 *local, uint16_t local_port,
                           const struct net_ipv6 *remote, uint16_t remote_port,
                           int error) {
  struct net_socket *socket =
      net_socket_find_tcp6(local, local_port, remote, remote_port);

  if (socket == NULL)
    return;
  socket->so_error = error;
  if (socket->tcp.state == TCP_SYN_SENT ||
      socket->tcp.state == TCP_SYN_RECEIVED ||
      socket->tcp.state == TCP_ESTABLISHED) {
    socket->tcp.reset = true;
    socket->tcp.state = TCP_CLOSED;
    socket->tcp.tx_pending = false;
    wait_queue_wake_all(&socket->wait);
  }
}

int net_tcp_connect(struct net_socket *socket, uint32_t address,
                    uint16_t port) {
  struct net_device *device = net_default();
  uint32_t local = socket->tcp.local_address;

  if (socket->tcp.state != TCP_CLOSED)
    return -EISCONN;

  if (local == 0) {
    if ((address & NET_IPV4(255, 0, 0, 0)) == NET_IPV4(127, 0, 0, 0))
      local = NET_IPV4(127, 0, 0, 1);
    else if (device != NULL)
      local = device->ipv4;
  }

  if (socket->tcp.local_port == 0) {
    int result = net_socket_bind(socket, AF_INET, &local, 0);

    if (result < 0)
      return result;
    local = socket->tcp.local_address;
  }

  socket->tcp.local_address = local;
  socket->tcp.remote_address = address;
  socket->tcp.remote_port = port;
  socket->tcp.snd_nxt = tcp_initial_seq++;
  socket->tcp.snd_una = socket->tcp.snd_nxt;
  socket->tcp.rcv_nxt = 0;
  socket->tcp.rx_head = 0;
  socket->tcp.rx_tail = 0;
  socket->tcp.rx_count = 0;
  socket->tcp.fin_received = false;
  socket->tcp.fin_sent = false;
  socket->tcp.reset = false;
  socket->tcp.state = TCP_SYN_SENT;
  socket->local_address = local;
  socket->local_port = socket->tcp.local_port;
  socket->remote_address = address;
  socket->remote_port = port;
  socket->connected = true;

  if (tcp_send_control(socket, TCP_FLAG_SYN, true) < 0) {
    socket->tcp.state = TCP_CLOSED;
    return -ENETUNREACH;
  }

  while (socket->tcp.state == TCP_SYN_SENT) {
    if (socket->tcp.reset) {
      socket->tcp.state = TCP_CLOSED;
      return -ECONNREFUSED;
    }
    if (!socket->tcp.tx_pending) {
      socket->tcp.state = TCP_CLOSED;
      return -ETIMEDOUT;
    }
    if (socket->nonblock)
      return -EINPROGRESS;
    tcp_poll_wait(socket);
  }

  if (socket->tcp.state != TCP_ESTABLISHED) {
    if (socket->tcp.reset)
      return -ECONNREFUSED;
    return -ETIMEDOUT;
  }

  return 0;
}

int net_tcp_connect6(struct net_socket *socket, const struct net_ipv6 *address,
                     uint16_t port) {
  struct net_device *device = net_default();
  struct net_ipv6 local = socket->tcp.local_address6;

  if (socket->tcp.state != TCP_CLOSED)
    return -EISCONN;
  if (address == NULL)
    return -EINVAL;

  if (net_ipv6_is_unspecified(&local)) {
    if (net_ipv6_is_loopback(address)) {
      memset(local.bytes, 0, 16);
      local.bytes[15] = 1;
    } else if (device != NULL && device->ipv6_enabled) {
      if (net_ipv6_is_link_local(address))
        local = device->ipv6_link_local;
      else
        local = device->ipv6_global;
    }
  }

  if (net_ipv6_is_unspecified(&local))
    return -ENETUNREACH;

  if (socket->tcp.local_port == 0) {
    int result = net_socket_bind(socket, AF_INET6, &local, 0);

    if (result < 0)
      return result;
    local = socket->tcp.local_address6;
  }

  socket->tcp.local_address6 = local;
  socket->tcp.remote_address6 = *address;
  socket->tcp.remote_port = port;
  socket->tcp.snd_nxt = tcp_initial_seq++;
  socket->tcp.snd_una = socket->tcp.snd_nxt;
  socket->tcp.rcv_nxt = 0;
  socket->tcp.rx_head = 0;
  socket->tcp.rx_tail = 0;
  socket->tcp.rx_count = 0;
  socket->tcp.fin_received = false;
  socket->tcp.fin_sent = false;
  socket->tcp.reset = false;
  socket->tcp.state = TCP_SYN_SENT;
  socket->local_address6 = local;
  socket->local_port = socket->tcp.local_port;
  socket->remote_address6 = *address;
  socket->remote_port = port;
  socket->connected = true;

  if (tcp_send_control(socket, TCP_FLAG_SYN, true) < 0) {
    socket->tcp.state = TCP_CLOSED;
    return -ENETUNREACH;
  }

  while (socket->tcp.state == TCP_SYN_SENT) {
    if (socket->tcp.reset) {
      int err = socket->so_error != 0 ? socket->so_error : -ECONNREFUSED;

      socket->tcp.state = TCP_CLOSED;
      return err;
    }
    if (!socket->tcp.tx_pending) {
      socket->tcp.state = TCP_CLOSED;
      return -ETIMEDOUT;
    }
    if (socket->nonblock)
      return -EINPROGRESS;
    tcp_poll_wait(socket);
  }

  if (socket->tcp.state != TCP_ESTABLISHED) {
    if (socket->tcp.reset)
      return socket->so_error != 0 ? socket->so_error : -ECONNREFUSED;
    return -ETIMEDOUT;
  }

  return 0;
}

int net_tcp_listen(struct net_socket *socket, int backlog) {
  if (socket->tcp.local_port == 0)
    return -EINVAL;

  if (backlog <= 0)
    backlog = 1;
  if (backlog > NET_TCP_BACKLOG)
    backlog = NET_TCP_BACKLOG;

  socket->tcp.backlog = (unsigned int)backlog;
  socket->tcp.pending_count = 0;
  socket->tcp.state = TCP_LISTEN;
  if (socket->family == AF_INET6)
    socket->tcp.local_address6 = socket->local_address6;
  else
    socket->tcp.local_address = socket->local_address;
  return 0;
}

struct net_socket *net_tcp_accept(struct net_socket *socket, uint32_t *address,
                                  uint16_t *port) {
  for (;;) {
    unsigned int index;

    net_poll();

    for (index = 0; index < socket->tcp.pending_count; index++) {
      struct net_socket *conn = socket->tcp.pending[index];

      if (conn == NULL)
        continue;
      if (conn->tcp.state == TCP_ESTABLISHED ||
          conn->tcp.state == TCP_CLOSE_WAIT) {
        tcp_pending_remove(socket, conn);
        conn->tcp.accepted = true;
        if (address != NULL)
          *address = conn->tcp.remote_address;
        if (port != NULL)
          *port = conn->tcp.remote_port;
        return conn;
      }
      if (conn->tcp.state == TCP_CLOSED || conn->tcp.reset) {
        tcp_pending_remove(socket, conn);
        net_socket_free(conn);
        index--;
      }
    }

    if (socket->tcp.state != TCP_LISTEN)
      return NULL;
    if (socket->nonblock)
      return NULL;
    tcp_poll_wait(socket);
  }
}

struct net_socket *net_tcp_accept6(struct net_socket *socket,
                                   struct net_ipv6 *address, uint16_t *port) {
  for (;;) {
    unsigned int index;

    net_poll();

    for (index = 0; index < socket->tcp.pending_count; index++) {
      struct net_socket *conn = socket->tcp.pending[index];

      if (conn == NULL)
        continue;
      if (conn->tcp.state == TCP_ESTABLISHED ||
          conn->tcp.state == TCP_CLOSE_WAIT) {
        tcp_pending_remove(socket, conn);
        conn->tcp.accepted = true;
        if (address != NULL)
          *address = conn->tcp.remote_address6;
        if (port != NULL)
          *port = conn->tcp.remote_port;
        return conn;
      }
      if (conn->tcp.state == TCP_CLOSED || conn->tcp.reset) {
        tcp_pending_remove(socket, conn);
        net_socket_free(conn);
        index--;
      }
    }

    if (socket->tcp.state != TCP_LISTEN)
      return NULL;
    if (socket->nonblock)
      return NULL;
    tcp_poll_wait(socket);
  }
}

int net_tcp_send(struct net_socket *socket, const void *data, size_t length) {
  const uint8_t *bytes = data;
  size_t sent = 0;

  if (socket->tcp.state != TCP_ESTABLISHED &&
      socket->tcp.state != TCP_CLOSE_WAIT)
    return -ENOTCONN;
  if (length == 0)
    return 0;

  while (sent < length) {
    size_t chunk = length - sent;
    int result;

    if (chunk > NET_TCP_MSS)
      chunk = NET_TCP_MSS;

    while (socket->tcp.tx_pending) {
      if (socket->nonblock)
        return sent > 0 ? (int)sent : -EAGAIN;
      tcp_poll_wait(socket);
    }

    if (socket->tcp.state != TCP_ESTABLISHED &&
        socket->tcp.state != TCP_CLOSE_WAIT)
      return sent > 0 ? (int)sent : -ENOTCONN;

    result = tcp_send_segment(socket, TCP_FLAG_ACK | TCP_FLAG_PSH, bytes + sent,
                              chunk, socket->tcp.snd_nxt, socket->tcp.rcv_nxt,
                              false);
    if (result < 0)
      return sent > 0 ? (int)sent : result;

    tcp_arm_retransmit(socket, TCP_FLAG_ACK | TCP_FLAG_PSH, bytes + sent, chunk,
                       socket->tcp.snd_nxt, false);
    socket->tcp.snd_nxt += (uint32_t)chunk;

    while (socket->tcp.tx_pending) {
      if (socket->tcp.reset)
        return sent > 0 ? (int)sent : -ECONNRESET;
      /*
       * The chunk was already transmitted and armed for retransmission, so
       * a non-blocking caller must not see -EAGAIN: it would resend the same
       * bytes. Report how much was accepted instead; the next chunk is
       * throttled by the first loop above while the segment is unacked.
       */
      if (socket->nonblock)
        break;
      tcp_poll_wait(socket);
    }

    if (socket->tcp.reset)
      return sent > 0 ? (int)sent : -ECONNRESET;

    sent += chunk;
  }

  return (int)sent;
}

int net_tcp_recv(struct net_socket *socket, void *data, size_t length) {
  uint8_t *out = data;
  size_t count = 0;

  if (socket == NULL)
    return -EINVAL;

  net_poll();

  if (socket->tcp.rx_count == 0) {
    if (socket->tcp.reset)
      return -ECONNRESET;
    if (socket->tcp.fin_received)
      return 0;
    if (socket->tcp.state == TCP_CLOSE_WAIT)
      return 0;
    if (socket->tcp.state == TCP_CLOSED)
      return -ENOTCONN;
    return -EAGAIN;
  }

  while (count < length && socket->tcp.rx_count > 0) {
    out[count++] = socket->tcp.rx[socket->tcp.rx_head];
    socket->tcp.rx_head = (socket->tcp.rx_head + 1U) % NET_TCP_RX_SIZE;
    socket->tcp.rx_count--;
  }

  return (int)count;
}

int net_tcp_close(struct net_socket *socket) {
  unsigned int wait_loops = 0;

  if (socket == NULL)
    return -EINVAL;

  if (socket->tcp.state == TCP_LISTEN || socket->tcp.state == TCP_CLOSED)
    return 0;

  if (socket->tcp.state == TCP_SYN_SENT) {
    socket->tcp.state = TCP_CLOSED;
    return 0;
  }

  if (socket->tcp.state == TCP_ESTABLISHED) {
    socket->tcp.fin_sent = true;
    (void)tcp_send_control(socket, TCP_FLAG_FIN | TCP_FLAG_ACK, false);
    socket->tcp.state = TCP_FIN_WAIT_1;
  } else if (socket->tcp.state == TCP_CLOSE_WAIT) {
    socket->tcp.fin_sent = true;
    (void)tcp_send_control(socket, TCP_FLAG_FIN | TCP_FLAG_ACK, false);
    socket->tcp.state = TCP_LAST_ACK;
  }

  /* Wait only for the ACK of our FIN. Waiting for the peer's FIN can
   * deadlock a single-process loopback client that closes both ends. */
  while (socket->tcp.state == TCP_FIN_WAIT_1 ||
         socket->tcp.state == TCP_CLOSING ||
         socket->tcp.state == TCP_LAST_ACK) {
    net_poll();
    if (socket->tcp.state == TCP_CLOSED || socket->tcp.reset)
      break;
    if (socket->tcp.state == TCP_FIN_WAIT_2)
      break;
    if (++wait_loops > 50)
      break;
    tcp_poll_wait(socket);
  }

  socket->tcp.state = TCP_CLOSED;
  return 0;
}

void net_tcp_tick(void) {
  struct net_socket *socket;
  uint32_t now;

  if (tcp_ticking)
    return;

  tcp_ticking = true;
  now = tcp_ticks();

  for (socket = net_socket_first(); socket != NULL; socket = socket->next) {
    if (socket->kind != NET_SOCKET_TCP)
      continue;

    if (socket->tcp.state == TCP_TIME_WAIT) {
      if ((uint32_t)(now - (uint32_t)socket->tcp.time_wait_ticks) >=
          NET_TCP_TIME_WAIT_TICKS)
        socket->tcp.state = TCP_CLOSED;
      continue;
    }

    if (!socket->tcp.tx_pending)
      continue;

    if ((uint32_t)(now - (uint32_t)socket->tcp.tx_ticks) <
        NET_TCP_RETRANSMIT_TICKS)
      continue;

    if (socket->tcp.tx_retries >= NET_TCP_MAX_RETRIES) {
      socket->tcp.tx_pending = false;
      socket->tcp.reset = true;
      socket->tcp.state = TCP_CLOSED;
      continue;
    }

    socket->tcp.tx_retries++;
    socket->tcp.tx_ticks = now;
    (void)tcp_send_segment(socket, socket->tcp.tx_flags,
                           socket->tcp.tx_len != 0 ? socket->tcp.tx : NULL,
                           socket->tcp.tx_len, socket->tcp.tx_seq,
                           socket->tcp.rcv_nxt, socket->tcp.tx_with_mss);
  }

  tcp_ticking = false;
}

bool net_tcp_socket_used(const struct net_socket *socket) {
  return socket != NULL && socket->used;
}
