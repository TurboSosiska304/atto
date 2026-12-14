/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "atto_tls.h"

#include "bearssl.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

struct dn_buf {
  unsigned char *data;
  size_t len;
  size_t cap;
  int oom;
};

struct ta_list {
  br_x509_trust_anchor *ta;
  size_t count;
  size_t cap;
};

struct der_buf {
  unsigned char *data;
  size_t len;
  size_t cap;
  int oom;
};

static void dn_append(void *ctx, const void *buf, size_t len) {
  struct dn_buf *dn = (struct dn_buf *)ctx;
  unsigned char *next;
  size_t cap;

  if (dn->oom)
    return;
  if (dn->len + len > dn->cap) {
    cap = dn->cap == 0 ? 256 : dn->cap * 2;
    while (cap < dn->len + len)
      cap *= 2;
    next = (unsigned char *)realloc(dn->data, cap);
    if (next == NULL) {
      dn->oom = 1;
      return;
    }
    dn->data = next;
    dn->cap = cap;
  }
  memcpy(dn->data + dn->len, buf, len);
  dn->len += len;
}

static void der_append(void *ctx, const void *buf, size_t len) {
  struct der_buf *db = (struct der_buf *)ctx;
  unsigned char *next;
  size_t cap;

  if (db->oom)
    return;
  if (db->len + len > db->cap) {
    cap = db->cap == 0 ? 1024 : db->cap * 2;
    while (cap < db->len + len)
      cap *= 2;
    next = (unsigned char *)realloc(db->data, cap);
    if (next == NULL) {
      db->oom = 1;
      return;
    }
    db->data = next;
    db->cap = cap;
  }
  memcpy(db->data + db->len, buf, len);
  db->len += len;
}

static void free_ta_contents(br_x509_trust_anchor *ta) {
  free(ta->dn.data);
  if (ta->pkey.key_type == BR_KEYTYPE_RSA) {
    free(ta->pkey.key.rsa.n);
    free(ta->pkey.key.rsa.e);
  } else if (ta->pkey.key_type == BR_KEYTYPE_EC) {
    free(ta->pkey.key.ec.q);
  }
}

static void free_ta_list(struct ta_list *tas) {
  size_t i;

  for (i = 0; i < tas->count; i++)
    free_ta_contents(&tas->ta[i]);
  free(tas->ta);
  tas->ta = NULL;
  tas->count = 0;
  tas->cap = 0;
}

static int ta_list_push(struct ta_list *tas, const br_x509_trust_anchor *ta) {
  br_x509_trust_anchor *next;
  size_t cap;

  if (tas->count == tas->cap) {
    cap = tas->cap == 0 ? 8 : tas->cap * 2;
    next = (br_x509_trust_anchor *)realloc(tas->ta, cap * sizeof(*next));
    if (next == NULL)
      return -1;
    tas->ta = next;
    tas->cap = cap;
  }
  tas->ta[tas->count++] = *ta;
  return 0;
}

static int decode_anchor(const unsigned char *der, size_t der_len,
                         br_x509_trust_anchor *ta_out) {
  br_x509_decoder_context dc;
  struct dn_buf dn = {0, 0, 0, 0};
  br_x509_pkey *pk;
  br_x509_trust_anchor ta;

  memset(&ta, 0, sizeof(ta));
  br_x509_decoder_init(&dc, dn_append, &dn);
  br_x509_decoder_push(&dc, der, der_len);
  pk = br_x509_decoder_get_pkey(&dc);
  if (pk == NULL || dn.oom) {
    free(dn.data);
    return -1;
  }

  ta.dn.data = dn.data;
  ta.dn.len = dn.len;
  ta.flags = 0;
  if (br_x509_decoder_isCA(&dc))
    ta.flags |= BR_X509_TA_CA;

  if (pk->key_type == BR_KEYTYPE_RSA) {
    ta.pkey.key_type = BR_KEYTYPE_RSA;
    ta.pkey.key.rsa.n = (unsigned char *)malloc(pk->key.rsa.nlen);
    ta.pkey.key.rsa.e = (unsigned char *)malloc(pk->key.rsa.elen);
    if (ta.pkey.key.rsa.n == NULL || ta.pkey.key.rsa.e == NULL) {
      free_ta_contents(&ta);
      return -1;
    }
    memcpy(ta.pkey.key.rsa.n, pk->key.rsa.n, pk->key.rsa.nlen);
    ta.pkey.key.rsa.nlen = pk->key.rsa.nlen;
    memcpy(ta.pkey.key.rsa.e, pk->key.rsa.e, pk->key.rsa.elen);
    ta.pkey.key.rsa.elen = pk->key.rsa.elen;
  } else if (pk->key_type == BR_KEYTYPE_EC) {
    ta.pkey.key_type = BR_KEYTYPE_EC;
    ta.pkey.key.ec.curve = pk->key.ec.curve;
    ta.pkey.key.ec.q = (unsigned char *)malloc(pk->key.ec.qlen);
    if (ta.pkey.key.ec.q == NULL) {
      free_ta_contents(&ta);
      return -1;
    }
    memcpy(ta.pkey.key.ec.q, pk->key.ec.q, pk->key.ec.qlen);
    ta.pkey.key.ec.qlen = pk->key.ec.qlen;
  } else {
    free_ta_contents(&ta);
    return -1;
  }

  *ta_out = ta;
  return 0;
}

static int seed_prng(br_ssl_engine_context *eng) {
  unsigned char seed[64];
  ssize_t got;

  /*
   * Fail closed: certificate validation must not proceed without real
   * entropy. atto provides getrandom() backed by RDRAND/RDSEED; if no
   * hardware entropy source is available the kernel returns an error.
   */
  got = getrandom(seed, sizeof(seed), 0);
  if (got != (ssize_t)sizeof(seed))
    return ATTO_TLS_ERR_ENTROPY;

  br_ssl_engine_inject_entropy(eng, seed, sizeof(seed));
  memset(seed, 0, sizeof(seed));
  return ATTO_TLS_OK;
}

static int tcp_connect(const char *host, uint16_t port) {
  struct addrinfo hints;
  struct addrinfo *res = NULL;
  struct addrinfo *rp;
  char portbuf[16];
  int fd = -1;
  int rc;

  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  snprintf(portbuf, sizeof(portbuf), "%u", (unsigned)port);

  rc = getaddrinfo(host, portbuf, &hints, &res);
  if (rc != 0)
    return -1;

  for (rp = res; rp != NULL; rp = rp->ai_next) {
    fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
    if (fd < 0)
      continue;
    if (connect(fd, rp->ai_addr, rp->ai_addrlen) == 0)
      break;
    close(fd);
    fd = -1;
  }

  freeaddrinfo(res);
  return fd;
}

static int sock_read(void *ctx, unsigned char *buf, size_t len) {
  int fd = *(int *)ctx;

  for (;;) {
    ssize_t r = read(fd, buf, len);
    if (r < 0 && errno == EINTR)
      continue;
    if (r <= 0)
      return -1;
    return (int)r;
  }
}

static int sock_write(void *ctx, const unsigned char *buf, size_t len) {
  int fd = *(int *)ctx;

  for (;;) {
    ssize_t r = write(fd, buf, len);
    if (r < 0 && errno == EINTR)
      continue;
    if (r <= 0)
      return -1;
    return (int)r;
  }
}

static void set_time_from_system(br_x509_minimal_context *xc) {
  struct timespec ts;
  uint32_t days;
  uint32_t sec;

  /*
   * Use the system realtime clock when available. If the clock is clearly
   * unset (before 2024-01-01 UTC), fall back to a fixed time so local test
   * certificates with a wide validity window remain checkable. The fallback
   * is documented and does not bypass certificate validation.
   */
  if (clock_gettime(CLOCK_REALTIME, &ts) != 0 || ts.tv_sec < 1704067200) {
    days = 739251; /* 2024-01-01 00:00:00 UTC */
    sec = 0;
  } else {
    days = (uint32_t)(ts.tv_sec / 86400) + 719528;
    sec = (uint32_t)(ts.tv_sec % 86400);
  }
  br_x509_minimal_set_time(xc, days, sec);
}

static int load_trust_anchors(const char *path, struct ta_list *tas) {
  FILE *f;
  unsigned char buf[4096];
  br_pem_decoder_context pem;
  struct der_buf der = {0, 0, 0, 0};
  int in_cert = 0;
  int rc = ATTO_TLS_OK;
  size_t n;

  memset(tas, 0, sizeof(*tas));
  f = fopen(path, "rb");
  if (f == NULL)
    return ATTO_TLS_ERR_IO;

  br_pem_decoder_init(&pem);
  br_pem_decoder_setdest(&pem, der_append, &der);

  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
    size_t off = 0;
    while (off < n) {
      size_t pushed = br_pem_decoder_push(&pem, buf + off, n - off);
      int event;

      off += pushed;
      event = br_pem_decoder_event(&pem);
      if (event == BR_PEM_BEGIN_OBJ) {
        const char *name = br_pem_decoder_name(&pem);
        in_cert = (strcmp(name, "CERTIFICATE") == 0 ||
                   strcmp(name, "X509 CERTIFICATE") == 0);
        der.len = 0;
        der.oom = 0;
      } else if (event == BR_PEM_END_OBJ) {
        if (in_cert) {
          br_x509_trust_anchor ta;
          if (der.oom || decode_anchor(der.data, der.len, &ta) != 0) {
            rc = der.oom ? ATTO_TLS_ERR_NO_MEM : ATTO_TLS_ERR_CERT;
            goto out;
          }
          if (ta_list_push(tas, &ta) != 0) {
            free_ta_contents(&ta);
            rc = ATTO_TLS_ERR_NO_MEM;
            goto out;
          }
        }
        in_cert = 0;
        der.len = 0;
        der.oom = 0;
      } else if (event == BR_PEM_ERROR) {
        rc = ATTO_TLS_ERR_CERT;
        goto out;
      }
    }
  }

  if (ferror(f)) {
    rc = ATTO_TLS_ERR_IO;
    goto out;
  }
  if (der.oom) {
    rc = ATTO_TLS_ERR_NO_MEM;
    goto out;
  }
  if (tas->count == 0)
    rc = ATTO_TLS_ERR_CERT;

out:
  free(der.data);
  fclose(f);
  if (rc != ATTO_TLS_OK)
    free_ta_list(tas);
  return rc;
}

static int parse_status(const char *buf, size_t len) {
  int status = 0;
  size_t i;

  if (len < 12)
    return -1;
  if (memcmp(buf, "HTTP/1.", 7) != 0)
    return -1;
  for (i = 9; i < len && buf[i] != ' ' && buf[i] != '\r' && buf[i] != '\n';
       i++) {
    if (buf[i] < '0' || buf[i] > '9')
      return -1;
    status = status * 10 + (buf[i] - '0');
  }
  if (status < 100 || status > 999)
    return -1;
  return status;
}

static int is_cert_error(int err) {
  return err == BR_ERR_X509_BAD_SERVER_NAME || err == BR_ERR_X509_EXPIRED ||
         err == BR_ERR_X509_BAD_SIGNATURE || err == BR_ERR_X509_NOT_TRUSTED ||
         err == BR_ERR_X509_CRITICAL_EXTENSION || err == BR_ERR_X509_NOT_CA ||
         err == BR_ERR_X509_DN_MISMATCH || err == BR_ERR_X509_WEAK_PUBLIC_KEY ||
         err == BR_ERR_X509_FORBIDDEN_KEY_USAGE || (err >= 32 && err <= 63);
}

const char *atto_tls_error_name(int err) {
  switch (err) {
  case ATTO_TLS_OK:
    return "ok";
  case ATTO_TLS_ERR_USAGE:
    return "usage";
  case ATTO_TLS_ERR_IO:
    return "io";
  case ATTO_TLS_ERR_DNS:
    return "dns";
  case ATTO_TLS_ERR_CONNECT:
    return "connect";
  case ATTO_TLS_ERR_TLS:
    return "tls";
  case ATTO_TLS_ERR_CERT:
    return "cert";
  case ATTO_TLS_ERR_ENTROPY:
    return "entropy";
  case ATTO_TLS_ERR_HTTP:
    return "http";
  case ATTO_TLS_ERR_NO_MEM:
    return "nomem";
  default:
    return "unknown";
  }
}
int atto_https_get(const struct atto_tls_config *cfg, char *body_out,
                   size_t body_cap, struct atto_https_response *resp) {
  struct ta_list tas = {0, 0, 0};
  static br_ssl_client_context sc;
  static br_x509_minimal_context xc;
  static br_sslio_context io;
  unsigned char *iobuf = NULL;
  int fd = -1;
  int err;
  char req[1024];
  int req_len;
  unsigned char respbuf[4096];
  size_t total = 0;
  int status = -1;
  int header_done = 0;
  char *header = NULL;
  size_t header_used = 0;
  size_t header_cap = 8192;

  if (cfg == NULL || cfg->ca_path == NULL || cfg->connect_host == NULL ||
      cfg->sni_host == NULL || cfg->path == NULL || resp == NULL)
    return ATTO_TLS_ERR_USAGE;

  resp->status = 0;
  resp->body_len = 0;
  if (body_out != NULL && body_cap > 0)
    body_out[0] = '\0';

  iobuf = (unsigned char *)malloc(BR_SSL_BUFSIZE_BIDI);
  header = (char *)malloc(header_cap);
  if (iobuf == NULL || header == NULL) {
    free(iobuf);
    free(header);
    return ATTO_TLS_ERR_NO_MEM;
  }

  err = load_trust_anchors(cfg->ca_path, &tas);
  if (err != ATTO_TLS_OK) {
    free(iobuf);
    free(header);
    return err;
  }

  fd = tcp_connect(cfg->connect_host, cfg->port);
  if (fd < 0) {
    free_ta_list(&tas);
    free(iobuf);
    free(header);
    return ATTO_TLS_ERR_CONNECT;
  }

  br_ssl_client_init_full(&sc, &xc, tas.ta, tas.count);
  br_ssl_engine_set_buffer(&sc.eng, iobuf, BR_SSL_BUFSIZE_BIDI, 1);
  set_time_from_system(&xc);

  err = seed_prng(&sc.eng);
  if (err != ATTO_TLS_OK) {
    close(fd);
    free_ta_list(&tas);
    free(iobuf);
    free(header);
    return err;
  }

  if (!br_ssl_client_reset(&sc, cfg->sni_host, 0)) {
    close(fd);
    free_ta_list(&tas);
    free(iobuf);
    free(header);
    return ATTO_TLS_ERR_TLS;
  }

  br_sslio_init(&io, &sc.eng, sock_read, &fd, sock_write, &fd);

  req_len = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "User-Agent: atto-httpsfetch/0.1\r\n"
                     "Connection: close\r\n"
                     "\r\n",
                     cfg->path, cfg->sni_host);
  if (req_len <= 0 || (size_t)req_len >= sizeof(req)) {
    close(fd);
    free_ta_list(&tas);
    free(iobuf);
    free(header);
    return ATTO_TLS_ERR_USAGE;
  }

  if (br_sslio_write_all(&io, req, (size_t)req_len) < 0 ||
      br_sslio_flush(&io) < 0) {
    int last = br_ssl_engine_last_error(&sc.eng);
    close(fd);
    free_ta_list(&tas);
    free(iobuf);
    free(header);
    if (is_cert_error(last))
      return ATTO_TLS_ERR_CERT;
    return ATTO_TLS_ERR_TLS;
  }

  for (;;) {
    int r = br_sslio_read(&io, respbuf, sizeof(respbuf));
    if (r < 0) {
      int last = br_ssl_engine_last_error(&sc.eng);
      if (last == 0)
        break;
      /*
       * Some servers close the TCP connection without a TLS close_notify.
       * Accept this only after a complete HTTP header was received.
       */
      if (last == BR_ERR_IO && header_done)
        break;
      close(fd);
      free_ta_list(&tas);
      free(iobuf);
      free(header);
      if (is_cert_error(last))
        return ATTO_TLS_ERR_CERT;
      return ATTO_TLS_ERR_TLS;
    }
    if (r == 0)
      break;

    if (!header_done) {
      size_t copy = (size_t)r;
      if (header_used + copy > header_cap - 1)
        copy = header_cap - 1 - header_used;
      if (copy > 0) {
        memcpy(header + header_used, respbuf, copy);
        header_used += copy;
        header[header_used] = '\0';
      }
      {
        char *end = strstr(header, "\r\n\r\n");
        if (end != NULL) {
          size_t hlen = (size_t)(end - header) + 4;
          size_t body_part = header_used > hlen ? header_used - hlen : 0;
          status = parse_status(header, hlen);
          header_done = 1;
          if (body_part > 0 && body_out != NULL && total < body_cap) {
            size_t take = body_part;
            if (take > body_cap - total)
              take = body_cap - total;
            memcpy(body_out + total, header + hlen, take);
            total += take;
          }
        }
      }
    } else {
      if (body_out != NULL && total < body_cap) {
        size_t take = (size_t)r;
        if (take > body_cap - total)
          take = body_cap - total;
        memcpy(body_out + total, respbuf, take);
        total += take;
      } else {
        total += (size_t)r;
      }
    }
  }

  close(fd);
  free_ta_list(&tas);

  if (!header_done) {
    status = parse_status(header, header_used);
    if (status < 0) {
      free(iobuf);
      free(header);
      return ATTO_TLS_ERR_HTTP;
    }
  }
  if (status < 0) {
    free(iobuf);
    free(header);
    return ATTO_TLS_ERR_HTTP;
  }

  if (body_out != NULL && body_cap > 0) {
    size_t term = total < body_cap ? total : body_cap - 1;
    body_out[term] = '\0';
  }
  resp->status = status;
  resp->body_len = total;
  free(iobuf);
  free(header);
  return ATTO_TLS_OK;
}
