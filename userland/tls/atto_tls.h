/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#ifndef ATTO_TLS_H
#define ATTO_TLS_H

#include <stddef.h>
#include <stdint.h>

enum atto_tls_error {
  ATTO_TLS_OK = 0,
  ATTO_TLS_ERR_USAGE = 1,
  ATTO_TLS_ERR_IO = 2,
  ATTO_TLS_ERR_DNS = 3,
  ATTO_TLS_ERR_CONNECT = 4,
  ATTO_TLS_ERR_TLS = 5,
  ATTO_TLS_ERR_CERT = 6,
  ATTO_TLS_ERR_ENTROPY = 7,
  ATTO_TLS_ERR_HTTP = 8,
  ATTO_TLS_ERR_NO_MEM = 9
};

struct atto_https_response {
  int status;
  size_t body_len;
};

struct atto_tls_config {
  const char *ca_path;
  const char *connect_host;
  const char *sni_host;
  const char *path;
  uint16_t port;
};

/*
 * Fetch https://connect_host:port/path over TLS 1.2.
 *
 * The certificate is validated against the PEM CA bundle at ca_path.
 * sni_host is used for SNI and hostname verification; it must match the
 * certificate. The function fails closed when entropy is unavailable.
 *
 * On success the response body is written to body_out (NUL-terminated when
 * cap > 0) and response metadata is stored in resp.
 */
int atto_https_get(const struct atto_tls_config *cfg, char *body_out,
                   size_t body_cap, struct atto_https_response *resp);

const char *atto_tls_error_name(int err);

#endif
