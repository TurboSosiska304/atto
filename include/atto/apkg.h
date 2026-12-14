/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define APKG_MAGIC "ATPKG1\0\0"
#define APKG_MAGIC_LEN 8U
#define APKG_VERSION 1U
#define APKG_HEADER_SIZE 64U
#define APKG_SIG_LEN 64U
#define APKG_HASH_LEN 32U
#define APKG_MAX_NAME 64U
#define APKG_MAX_VERSION 32U
#define APKG_MAX_ARCH 16U
#define APKG_MAX_PATH 256U
#define APKG_MAX_DEPS 32U
#define APKG_MAX_FILES 256U

#define APKG_MANIFEST_FMT "apkg-manifest-v1"
#define APKG_INDEX_FMT "apkg-index-v1"

enum apkg_file_type {
  APKG_FILE_REG = 0,
  APKG_FILE_DIR = 1,
  APKG_FILE_SYM = 2,
};

struct apkg_header {
  uint8_t magic[8];
  uint32_t version;
  uint32_t header_size;
  uint64_t manifest_size;
  uint64_t payload_size;
  uint32_t signature_size;
  uint32_t flags;
  uint8_t reserved[24];
};

struct apkg_file_entry {
  enum apkg_file_type type;
  uint32_t mode;
  uint64_t size;
  uint8_t sha256[APKG_HASH_LEN];
  char path[APKG_MAX_PATH];
  char link_target[APKG_MAX_PATH];
};

struct apkg_dep {
  char name[APKG_MAX_NAME];
  char op[3]; /* "", "=", ">=", "<=" */
  char version[APKG_MAX_VERSION];
};

struct apkg_manifest {
  char name[APKG_MAX_NAME];
  char version[APKG_MAX_VERSION];
  char arch[APKG_MAX_ARCH];
  char summary[128];
  char payload_sha256_hex[65];
  uint64_t payload_size;
  struct apkg_dep deps[APKG_MAX_DEPS];
  size_t dep_count;
  struct apkg_file_entry files[APKG_MAX_FILES];
  size_t file_count;
};

struct apkg_index_entry {
  char name[APKG_MAX_NAME];
  char version[APKG_MAX_VERSION];
  char arch[APKG_MAX_ARCH];
  char filename[APKG_MAX_PATH];
  char sha256_hex[65];
  uint64_t size;
  char deps[256];
};

/* Portable helpers. */
int apkg_hex_encode(const uint8_t *in, size_t len, char *out, size_t out_cap);
int apkg_hex_decode(const char *hex, uint8_t *out, size_t out_cap);
int apkg_sha256_hex(const void *data, size_t len, char out[65]);

int apkg_parse_header(const uint8_t *buf, size_t len, struct apkg_header *out);
int apkg_header_encode(const struct apkg_header *hdr,
                       uint8_t out[APKG_HEADER_SIZE]);

/*
 * Canonical signing payload:
 * "ATPKG-SIGN-V1\nmanifest-sha256=<hex>\npayload-sha256=<hex>\n
 *  manifest-size=<dec>\npayload-size=<dec>\n"
 */
int apkg_signing_payload(const uint8_t manifest_sha256[APKG_HASH_LEN],
                         const uint8_t payload_sha256[APKG_HASH_LEN],
                         uint64_t manifest_size, uint64_t payload_size,
                         char *out, size_t out_cap, size_t *out_len);

int apkg_manifest_parse(const char *text, size_t len, struct apkg_manifest *m);
int apkg_path_is_safe(const char *path);

/* Tar (ustar) reader for payload. */
struct apkg_tar_entry {
  char name[APKG_MAX_PATH];
  char linkname[APKG_MAX_PATH];
  uint32_t mode;
  uint64_t size;
  char typeflag;
};

int apkg_tar_next(const uint8_t *buf, size_t len, size_t *off,
                  struct apkg_tar_entry *out, const uint8_t **data);

/* Version compare: returns <0,0,>0. Accepts simple numeric dotted versions. */
int apkg_version_cmp(const char *a, const char *b);
int apkg_dep_satisfied(const char *have_version, const char *op,
                       const char *want_version);
