#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

import socket
import sys

host = sys.argv[1] if len(sys.argv) > 1 else "fec0::2"
port = int(sys.argv[2]) if len(sys.argv) > 2 else 12345

sock = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
sock.bind((host, port))
print(f"udp6-echo: listening on [{host}]:{port}", flush=True)

try:
    while True:
        data, address = sock.recvfrom(2048)
        sock.sendto(data, address)
except KeyboardInterrupt:
    pass
