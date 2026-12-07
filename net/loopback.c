/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/net.h>

#include "net_internal.h"

#include <stddef.h>
#include <stdint.h>

static struct net_device loopback;

static int loopback_transmit(struct net_device *device, const void *frame,
                             size_t length) {
  (void)device;
  (void)frame;
  (void)length;
  return 0;
}

static const struct net_ops loopback_ops = {
    .transmit = loopback_transmit,
};

void net_loopback_init(void) {
  loopback.name[0] = 'l';
  loopback.name[1] = 'o';
  loopback.name[2] = '\0';
  loopback.mac[0] = 0;
  loopback.mac[1] = 0;
  loopback.mac[2] = 0;
  loopback.mac[3] = 0;
  loopback.mac[4] = 0;
  loopback.mac[5] = 0;
  loopback.mtu = NET_MAX_PAYLOAD;
  loopback.ipv4 = NET_IPV4(127, 0, 0, 1);
  loopback.netmask = NET_IPV4(255, 0, 0, 0);
  loopback.gateway = 0;
  loopback.ops = &loopback_ops;
  loopback.private_data = NULL;
  loopback.next = NULL;
  (void)net_register(&loopback);
}

struct net_device *net_loopback_device(void) {
  return &loopback;
}
