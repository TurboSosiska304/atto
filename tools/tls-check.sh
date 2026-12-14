#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

iso=$1
root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
pki="$root/tools/tls-test-pki"

for cmd in python3; do
  if ! command -v "$cmd" >/dev/null 2>&1; then
    echo "tls-check: $cmd not found" >&2
    exit 1
  fi
done

log=$(mktemp)
srvlog=$(mktemp)
trap 'rm -f "$log" "$srvlog"; if [ -n "${srv_pid:-}" ]; then kill "$srv_pid" 2>/dev/null || true; wait "$srv_pid" 2>/dev/null || true; fi' EXIT HUP INT TERM

python3 - "$pki" >"$srvlog" 2>&1 <<'PY' &
import http.server, os, ssl, sys, threading

pki = sys.argv[1]

class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"hello tls\n"
        self.send_response(200)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, fmt, *args):
        pass

class TLSServer(http.server.ThreadingHTTPServer):
    allow_reuse_address = True
    daemon_threads = True

    def __init__(self, addr, handler, cert, key):
        super().__init__(addr, handler)
        self.ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        self.ctx.maximum_version = ssl.TLSVersion.TLSv1_2
        self.ctx.load_cert_chain(certfile=cert, keyfile=key)

    def get_request(self):
        sock, addr = self.socket.accept()
        return self.ctx.wrap_socket(sock, server_side=True), addr

    def handle_error(self, request, client_address):
        pass


def serve(port, cert, key):
    httpd = TLSServer(("0.0.0.0", port), Handler, cert, key)
    httpd.serve_forever()

servers = [
    (4443, os.path.join(pki, "server.pem"), os.path.join(pki, "server.key")),
    (4444, os.path.join(pki, "expired.pem"), os.path.join(pki, "server.key")),
    (4445, os.path.join(pki, "tampered.pem"), os.path.join(pki, "server.key")),
    (4446, os.path.join(pki, "server.pem"), os.path.join(pki, "server.key")),
    (4447, os.path.join(pki, "server.pem"), os.path.join(pki, "server.key")),
]

for port, cert, key in servers:
    t = threading.Thread(target=serve, args=(port, cert, key), daemon=True)
    t.start()

print("ready", flush=True)
threading.Event().wait()
PY
srv_pid=$!

# Wait for server readiness.
for _ in 1 2 3 4 5 6 7 8 9 10; do
  if grep -q "ready" "$srvlog" 2>/dev/null; then
    break
  fi
  sleep 1
done
if ! grep -q "ready" "$srvlog" 2>/dev/null; then
  echo "tls-check: test HTTPS server did not start" >&2
  cat "$srvlog" >&2
  exit 1
fi

{
  sleep 6
  printf 'dhcp\r'
  sleep 6
  printf 'dash\r'
  sleep 2
  printf 'httpsfetch -c /etc/ssl/atto-test-ca.pem -H atto.test https://10.0.2.2:4443/hello\n'
  sleep 5
  printf 'httpsfetch -c /etc/ssl/atto-test-ca.pem -H wrong.test https://10.0.2.2:4446/hello\n'
  sleep 5
  printf 'httpsfetch -c /etc/ssl/wrongca.pem -H atto.test https://10.0.2.2:4447/hello\n'
  sleep 5
  printf 'httpsfetch -c /etc/ssl/atto-test-ca.pem -H atto.test https://10.0.2.2:4444/hello\n'
  sleep 5
  printf 'httpsfetch -c /etc/ssl/atto-test-ca.pem -H atto.test https://10.0.2.2:4445/hello\n'
  sleep 5
  printf 'exit\n'
  sleep 1
  printf 'exit\r'
} | ATTO_QEMU_NET=user "$(dirname "$0")/run-qemu.sh" "$iso" 70 "$log" || true

for marker in \
  "status 200" \
  "hello tls" \
  "httpsfetch ok"; do
  if ! grep -q "$marker" "$log"; then
    echo "tls-check: missing marker: $marker" >&2
    cat "$log" >&2
    exit 1
  fi
done

# Each rejection case must report a cert/tls error and a non-success exit is
# surfaced by the shell as a command failure in our demo's output.
for marker in \
  "httpsfetch: error: cert"; do
  count=$(grep -c "$marker" "$log" || true)
  if [ "$count" -lt 4 ]; then
    echo "tls-check: expected at least 4 cert errors, got $count" >&2
    cat "$log" >&2
    exit 1
  fi
done

# Entropy-failure path: run without RDRAND/RDSEED so getrandom() fails closed.
elog=$(mktemp)
trap 'rm -f "$log" "$srvlog" "$elog"; if [ -n "${srv_pid:-}" ]; then kill "$srv_pid" 2>/dev/null || true; wait "$srv_pid" 2>/dev/null || true; fi' EXIT HUP INT TERM
{
  sleep 6
  printf 'dhcp\r'
  sleep 6
  printf 'dash\r'
  sleep 2
  printf 'httpsfetch -c /etc/ssl/atto-test-ca.pem -H atto.test https://10.0.2.2:4443/hello\n'
  sleep 5
  printf 'exit\n'
  sleep 1
  printf 'exit\r'
} | ATTO_QEMU_NET=user ATTO_QEMU_CPU=qemu64 "$(dirname "$0")/run-qemu.sh" "$iso" 60 "$elog" || true

if ! grep -q "httpsfetch: error: entropy" "$elog"; then
  echo "tls-check: missing entropy failure marker" >&2
  cat "$elog" >&2
  exit 1
fi
if grep -q "httpsfetch ok" "$elog"; then
  echo "tls-check: fetch unexpectedly succeeded without entropy" >&2
  cat "$elog" >&2
  exit 1
fi

echo "tls-check: passed"
