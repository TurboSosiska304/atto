#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

"""Minimal DHCPv4 test server for the atto renewal check.

dnsmasq clamps lease times to two minutes, which makes T1/T2 renewal tests
slow. This server hands out a configurable short lease and can ignore unicast
RENEWING requests so the client is forced through REBINDING as well.

It is a test tool only and is never part of the kernel or initramfs.
"""

import argparse
import socket
import struct
import sys

MAGIC = b"\x63\x82\x53\x63"
DHCPDISCOVER = 1
DHCPOFFER = 2
DHCPREQUEST = 3
DHCPACK = 5
DHCPNAK = 6


def parse_packet(data):
    if len(data) < 240 or data[0] != 1 or data[236:240] != MAGIC:
        return None

    packet = {
        "xid": data[4:8],
        "flags": struct.unpack("!H", data[10:12])[0],
        "ciaddr": data[12:16],
        "mac": data[28:34],
        "message_type": 0,
        "server_id": None,
        "requested": None,
    }

    index = 240
    while index < len(data):
        code = data[index]
        if code == 0:
            index += 1
            continue
        if code == 255:
            break
        if index + 1 >= len(data):
            break
        length = data[index + 1]
        value = data[index + 2 : index + 2 + length]
        if code == 53 and length == 1:
            packet["message_type"] = value[0]
        elif code == 54 and length == 4:
            packet["server_id"] = value
        elif code == 50 and length == 4:
            packet["requested"] = value
        index += 2 + length

    return packet


def build_reply(packet, message_type, args):
    reply = bytearray(240)
    reply[0] = 2
    reply[1] = 1
    reply[2] = 6
    reply[4:8] = packet["xid"]
    reply[10:12] = struct.pack("!H", packet["flags"])
    reply[16:20] = socket.inet_aton(args.address)
    reply[20:24] = socket.inet_aton(args.server)
    reply[28:44] = packet["mac"].ljust(16, b"\x00")
    reply[236:240] = MAGIC

    options = bytearray()
    options += bytes([53, 1, message_type])
    options += bytes([54, 4]) + socket.inet_aton(args.server)
    options += bytes([51, 4]) + struct.pack("!I", args.lease)
    options += bytes([1, 4]) + socket.inet_aton(args.netmask)
    options += bytes([3, 4]) + socket.inet_aton(args.router)
    options += bytes([6, 4]) + socket.inet_aton(args.dns)
    options += bytes([255])
    return bytes(reply) + bytes(options)


def send_reply(sock, packet, payload):
    if packet["flags"] & 0x8000:
        destination = ("255.255.255.255", 68)
    else:
        destination = (socket.inet_ntoa(packet["ciaddr"]), 68)
    sock.sendto(payload, destination)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--interface", default="atto-br0")
    parser.add_argument("--server", default="10.0.2.2")
    parser.add_argument("--address", default="10.0.2.15")
    parser.add_argument("--netmask", default="255.255.255.0")
    parser.add_argument("--router", default="10.0.2.2")
    parser.add_argument("--dns", default="10.0.2.2")
    parser.add_argument("--lease", type=int, default=20)
    parser.add_argument(
        "--ignore-unicast-renew",
        action="store_true",
        help="ignore RENEWING requests so the client reaches REBINDING",
    )
    args = parser.parse_args()

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    sock.setsockopt(
        socket.SOL_SOCKET, socket.SO_BINDTODEVICE, args.interface.encode() + b"\0"
    )
    sock.bind(("0.0.0.0", 67))

    print(
        f"dhcp-test-server: address={args.address} lease={args.lease}s "
        f"ignore_unicast_renew={args.ignore_unicast_renew}",
        flush=True,
    )

    while True:
        data, _ = sock.recvfrom(2048)
        packet = parse_packet(data)
        if packet is None or packet["message_type"] == 0:
            continue

        message_type = packet["message_type"]
        ciaddr = packet["ciaddr"]
        broadcast = bool(packet["flags"] & 0x8000)
        kind = "broadcast" if broadcast else "unicast"

        if message_type == DHCPDISCOVER:
            print(f"dhcp-test-server: DISCOVER {kind}", flush=True)
            send_reply(sock, packet, build_reply(packet, DHCPOFFER, args))
        elif message_type == DHCPREQUEST:
            renewing = ciaddr != b"\x00\x00\x00\x00"
            if renewing:
                state = "rebind" if broadcast else "renew"
            else:
                state = "select"
            print(
                f"dhcp-test-server: REQUEST state={state} ciaddr="
                f"{socket.inet_ntoa(ciaddr)}",
                flush=True,
            )
            if args.ignore_unicast_renew and renewing and not broadcast:
                print("dhcp-test-server: ignore unicast renewal", flush=True)
                continue
            send_reply(sock, packet, build_reply(packet, DHCPACK, args))
            print(f"dhcp-test-server: ACK state={state}", flush=True)
        else:
            print(
                f"dhcp-test-server: message type={message_type}",
                flush=True,
            )


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
