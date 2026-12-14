/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "atto_tls.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(void) {
  fprintf(stderr,
          "usage: httpsfetch [-c ca.pem] [-H sni-host] [-p port] URL\n");
}

static int parse_url(const char *url, char *host, size_t host_cap, char *path,
                     size_t path_cap, uint16_t *port) {
  const char *p;
  const char *slash;
  const char *colon;
  size_t host_len;

  if (strncmp(url, "https://", 8) != 0)
    return -1;
  p = url + 8;
  slash = strchr(p, '/');
  if (slash == NULL)
    slash = p + strlen(p);

  colon = memchr(p, ':', (size_t)(slash - p));
  if (colon != NULL) {
    char *end = NULL;
    long v = strtol(colon + 1, &end, 10);
    if (end != slash || v <= 0 || v > 65535)
      return -1;
    *port = (uint16_t)v;
    host_len = (size_t)(colon - p);
  } else {
    *port = 443;
    host_len = (size_t)(slash - p);
  }

  if (host_len == 0 || host_len + 1 > host_cap)
    return -1;
  memcpy(host, p, host_len);
  host[host_len] = '\0';

  if (*slash == '\0') {
    if (path_cap < 2)
      return -1;
    path[0] = '/';
    path[1] = '\0';
  } else {
    size_t path_len = strlen(slash);
    if (path_len + 1 > path_cap)
      return -1;
    memcpy(path, slash, path_len + 1);
  }
  return 0;
}

int main(int argc, char **argv) {
  const char *ca_path = "/etc/ssl/ca-bundle.pem";
  const char *sni_host = NULL;
  const char *url = NULL;
  char host[256];
  char path[1024];
  uint16_t port = 443;
  struct atto_tls_config cfg;
  struct atto_https_response resp;
  static char body[65536];
  int err;
  int i;

  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
      ca_path = argv[++i];
    } else if (strcmp(argv[i], "-H") == 0 && i + 1 < argc) {
      sni_host = argv[++i];
    } else if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
      port = (uint16_t)atoi(argv[++i]);
    } else if (argv[i][0] == '-') {
      usage();
      return 2;
    } else {
      url = argv[i];
    }
  }

  if (url == NULL) {
    usage();
    return 2;
  }

  if (parse_url(url, host, sizeof(host), path, sizeof(path), &port) != 0) {
    fprintf(stderr, "httpsfetch: bad url\n");
    return 2;
  }

  memset(&cfg, 0, sizeof(cfg));
  cfg.ca_path = ca_path;
  cfg.connect_host = host;
  cfg.sni_host = sni_host != NULL ? sni_host : host;
  cfg.path = path;
  cfg.port = port;

  err = atto_https_get(&cfg, body, sizeof(body) - 1, &resp);
  if (err != ATTO_TLS_OK) {
    fprintf(stderr, "httpsfetch: error: %s\n", atto_tls_error_name(err));
    return 1;
  }

  printf("status %d\n", resp.status);
  fwrite(body, 1, resp.body_len, stdout);
  if (resp.body_len == 0 || body[resp.body_len - 1] != '\n')
    fputc('\n', stdout);
  printf("httpsfetch ok\n");
  return 0;
}
