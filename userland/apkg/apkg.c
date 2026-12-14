/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/apkg.h>
#include <atto/crypto.h>
#include <atto/ed25519.h>

#include "atto_tls.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define APKG_DEFAULT_ROOT "/"
#define APKG_DEFAULT_DB "/var/lib/apkg"
#define APKG_DEFAULT_REPO "/repo"
#define APKG_DEFAULT_CA "/etc/ssl/ca-bundle.pem"

struct apkg_options {
  const char *root;
  const char *db;
  const char *repo;
  const char *pubkey_hex;
  const char *ca_path;
  const char *connect_host;
  int insecure_no_verify;
  int force;
};

static void die(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "apkg: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
  exit(1);
}

static void warnx(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "apkg: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
}

static int file_exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0;
}

static int mkdir_p(const char *path, mode_t mode) {
  char tmp[APKG_MAX_PATH];
  size_t len;
  size_t i;

  if (path == NULL)
    return -1;
  len = strlen(path);
  if (len == 0 || len >= sizeof(tmp))
    return -1;
  memcpy(tmp, path, len + 1);
  if (len > 1 && tmp[len - 1] == '/')
    tmp[len - 1] = '\0';
  for (i = 1; tmp[i] != '\0'; i++) {
    if (tmp[i] == '/') {
      tmp[i] = '\0';
      if (mkdir(tmp, mode) != 0 && errno != EEXIST)
        return -1;
      tmp[i] = '/';
    }
  }
  if (mkdir(tmp, mode) != 0 && errno != EEXIST)
    return -1;
  return 0;
}

static int read_file_all(const char *path, uint8_t **out, size_t *out_len) {
  FILE *f;
  long sz;
  uint8_t *buf;
  size_t rd;

  f = fopen(path, "rb");
  if (f == NULL)
    return -1;
  if (fseek(f, 0, SEEK_END) != 0) {
    fclose(f);
    return -1;
  }
  sz = ftell(f);
  if (sz < 0) {
    fclose(f);
    return -1;
  }
  if (fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    return -1;
  }
  buf = (uint8_t *)malloc((size_t)sz + 1);
  if (buf == NULL) {
    fclose(f);
    return -1;
  }
  rd = fread(buf, 1, (size_t)sz, f);
  fclose(f);
  if (rd != (size_t)sz) {
    free(buf);
    return -1;
  }
  buf[rd] = '\0';
  *out = buf;
  *out_len = rd;
  return 0;
}

static int write_file_all(const char *path, const void *data, size_t len) {
  char tmppath[APKG_MAX_PATH];
  FILE *f;
  size_t wr;
  int n;

  n = snprintf(tmppath, sizeof(tmppath), "%s.tmp", path);
  if (n < 0 || (size_t)n >= sizeof(tmppath))
    return -1;
  f = fopen(tmppath, "wb");
  if (f == NULL)
    return -1;
  wr = fwrite(data, 1, len, f);
  if (wr != len) {
    fclose(f);
    unlink(tmppath);
    return -1;
  }
  if (fflush(f) != 0) {
    fclose(f);
    unlink(tmppath);
    return -1;
  }
  if (fclose(f) != 0) {
    unlink(tmppath);
    return -1;
  }
  if (rename(tmppath, path) != 0) {
    unlink(tmppath);
    return -1;
  }
  return 0;
}

static int copy_file(const char *src, const char *dst, mode_t mode) {
  uint8_t *buf = NULL;
  size_t len = 0;
  int rc;

  if (read_file_all(src, &buf, &len) != 0)
    return -1;
  rc = write_file_all(dst, buf, len);
  free(buf);
  if (rc == 0)
    chmod(dst, mode);
  return rc;
}

static void join_path(char *out, size_t out_cap, const char *a, const char *b) {
  int n;
  if (strcmp(a, "/") == 0)
    n = snprintf(out, out_cap, "/%s", b);
  else
    n = snprintf(out, out_cap, "%s/%s", a, b);
  if (n < 0 || (size_t)n >= out_cap)
    die("path too long");
}

static void join_path3(char *out, size_t out_cap, const char *a, const char *b,
                       const char *c) {
  char tmp[APKG_MAX_PATH];
  join_path(tmp, sizeof(tmp), a, b);
  join_path(out, out_cap, tmp, c);
}

static int load_pubkey(const struct apkg_options *opt, uint8_t pk[32]) {
  const char *hex = opt->pubkey_hex;
  char buf[256];
  FILE *f;
  size_t n;

  if (hex == NULL) {
    hex = getenv("APKG_PUBKEY_HEX");
  }
  if (hex == NULL) {
    const char *path = getenv("APKG_PUBKEY_FILE");
    if (path == NULL)
      path = "/etc/apkg/trusted.pub";
    f = fopen(path, "rb");
    if (f != NULL) {
      n = fread(buf, 1, sizeof(buf) - 1, f);
      fclose(f);
      while (n > 0 &&
             (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' '))
        n--;
      buf[n] = '\0';
      hex = buf;
    }
  }
  if (hex == NULL)
    return -1;
  if (apkg_hex_decode(hex, pk, 32) != 32)
    return -1;
  return 0;
}

static int verify_signature(const uint8_t pk[32], const uint8_t *msg,
                            size_t msg_len, const uint8_t sig[64]) {
  return atto_ed25519_verify(pk, msg, msg_len, sig) == 0 ? 0 : -1;
}

struct loaded_pkg {
  uint8_t *data;
  size_t len;
  struct apkg_header hdr;
  struct apkg_manifest manifest;
  const uint8_t *manifest_bytes;
  const uint8_t *payload_bytes;
  const uint8_t *sig_bytes;
};

static void loaded_pkg_free(struct loaded_pkg *p) {
  if (p->data != NULL)
    free(p->data);
  memset(p, 0, sizeof(*p));
}

static int load_package(const char *path, const struct apkg_options *opt,
                        struct loaded_pkg *pkg) {
  uint8_t manifest_hash[32];
  uint8_t payload_hash[32];
  char sign_msg[512];
  size_t sign_len = 0;
  uint8_t pk[32];
  int rc;

  memset(pkg, 0, sizeof(*pkg));
  if (read_file_all(path, &pkg->data, &pkg->len) != 0) {
    warnx("cannot read %s", path);
    return -1;
  }
  if (apkg_parse_header(pkg->data, pkg->len, &pkg->hdr) != 0) {
    warnx("bad package header: %s", path);
    return -1;
  }
  if (pkg->len != APKG_HEADER_SIZE + pkg->hdr.manifest_size +
                      pkg->hdr.payload_size + pkg->hdr.signature_size) {
    warnx("package size mismatch: %s", path);
    return -1;
  }
  pkg->manifest_bytes = pkg->data + APKG_HEADER_SIZE;
  pkg->payload_bytes = pkg->manifest_bytes + pkg->hdr.manifest_size;
  pkg->sig_bytes = pkg->payload_bytes + pkg->hdr.payload_size;

  if (apkg_manifest_parse((const char *)pkg->manifest_bytes,
                          (size_t)pkg->hdr.manifest_size,
                          &pkg->manifest) != 0) {
    warnx("bad manifest: %s", path);
    return -1;
  }

  /* verify payload hash from manifest */
  atto_sha256(pkg->payload_bytes, (size_t)pkg->hdr.payload_size, payload_hash);
  {
    char ph[65];
    apkg_hex_encode(payload_hash, 32, ph, sizeof(ph));
    if (strcmp(ph, pkg->manifest.payload_sha256_hex) != 0) {
      warnx("payload hash mismatch: %s", path);
      return -1;
    }
  }
  if (pkg->manifest.payload_size != pkg->hdr.payload_size) {
    warnx("payload size mismatch: %s", path);
    return -1;
  }

  /* verify manifest file entries against tar */
  {
    size_t off = 0;
    size_t file_idx = 0;
    for (;;) {
      struct apkg_tar_entry te;
      const uint8_t *tdata = NULL;
      rc = apkg_tar_next(pkg->payload_bytes, (size_t)pkg->hdr.payload_size,
                         &off, &te, &tdata);
      if (rc == 1)
        break;
      if (rc != 0) {
        warnx("bad tar payload: %s", path);
        return -1;
      }
      if (te.typeflag == '5') {
        /* dir */
        struct apkg_file_entry *fe = NULL;
        size_t i;
        char name[APKG_MAX_PATH];
        strncpy(name, te.name, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
        if (strlen(name) > 0 && name[strlen(name) - 1] == '/')
          name[strlen(name) - 1] = '\0';
        if (!apkg_path_is_safe(name)) {
          warnx("unsafe path in tar: %s", te.name);
          return -1;
        }
        for (i = 0; i < pkg->manifest.file_count; i++) {
          if (pkg->manifest.files[i].type == APKG_FILE_DIR &&
              strcmp(pkg->manifest.files[i].path, name) == 0) {
            fe = &pkg->manifest.files[i];
            break;
          }
        }
        if (fe == NULL) {
          warnx("tar dir not in manifest: %s", name);
          return -1;
        }
        (void)fe;
        file_idx++;
      } else if (te.typeflag == '2') {
        struct apkg_file_entry *fe = NULL;
        size_t i;
        if (!apkg_path_is_safe(te.name)) {
          warnx("unsafe symlink path: %s", te.name);
          return -1;
        }
        if (strstr(te.linkname, "..") != NULL || te.linkname[0] == '/') {
          warnx("unsafe symlink target: %s -> %s", te.name, te.linkname);
          return -1;
        }
        for (i = 0; i < pkg->manifest.file_count; i++) {
          if (pkg->manifest.files[i].type == APKG_FILE_SYM &&
              strcmp(pkg->manifest.files[i].path, te.name) == 0) {
            fe = &pkg->manifest.files[i];
            break;
          }
        }
        if (fe == NULL) {
          warnx("tar symlink not in manifest: %s", te.name);
          return -1;
        }
        if (strcmp(fe->link_target, te.linkname) != 0) {
          warnx("symlink target mismatch: %s", te.name);
          return -1;
        }
        file_idx++;
      } else if (te.typeflag == '0') {
        struct apkg_file_entry *fe = NULL;
        size_t i;
        uint8_t fh[32];
        char fh_hex[65];
        if (!apkg_path_is_safe(te.name)) {
          warnx("unsafe path in tar: %s", te.name);
          return -1;
        }
        for (i = 0; i < pkg->manifest.file_count; i++) {
          if (pkg->manifest.files[i].type == APKG_FILE_REG &&
              strcmp(pkg->manifest.files[i].path, te.name) == 0) {
            fe = &pkg->manifest.files[i];
            break;
          }
        }
        if (fe == NULL) {
          warnx("tar file not in manifest: %s", te.name);
          return -1;
        }
        if (fe->size != te.size) {
          warnx("size mismatch: %s", te.name);
          return -1;
        }
        atto_sha256(tdata, (size_t)te.size, fh);
        apkg_hex_encode(fh, 32, fh_hex, sizeof(fh_hex));
        {
          char want[65];
          apkg_hex_encode(fe->sha256, 32, want, sizeof(want));
          if (strcmp(fh_hex, want) != 0) {
            warnx("file hash mismatch: %s", te.name);
            return -1;
          }
        }
        file_idx++;
      } else {
        warnx("unsupported tar entry type '%c' for %s", te.typeflag, te.name);
        return -1;
      }
    }
    if (file_idx != pkg->manifest.file_count) {
      warnx("manifest/tar entry count mismatch: %s", path);
      return -1;
    }
  }

  atto_sha256(pkg->manifest_bytes, (size_t)pkg->hdr.manifest_size,
              manifest_hash);
  if (apkg_signing_payload(manifest_hash, payload_hash, pkg->hdr.manifest_size,
                           pkg->hdr.payload_size, sign_msg, sizeof(sign_msg),
                           &sign_len) != 0) {
    warnx("signing payload error");
    return -1;
  }

  if (opt->insecure_no_verify) {
    warnx("WARNING: signature verification disabled (--insecure-no-verify)");
    return 0;
  }

  if (load_pubkey(opt, pk) != 0) {
    warnx("no trusted public key (use --pubkey/--pubkey-file/APKG_PUBKEY_HEX "
          "or --insecure-no-verify)");
    return -1;
  }
  if (verify_signature(pk, (const uint8_t *)sign_msg, sign_len,
                       pkg->sig_bytes) != 0) {
    warnx("signature verification failed: %s", path);
    return -1;
  }
  return 0;
}

static void db_pkg_dir(const struct apkg_options *opt, const char *name,
                       char *out, size_t cap) {
  char tmp[APKG_MAX_PATH];
  join_path(tmp, sizeof(tmp), opt->db, "installed");
  join_path(out, cap, tmp, name);
}

static int db_is_installed(const struct apkg_options *opt, const char *name) {
  char p[APKG_MAX_PATH];
  db_pkg_dir(opt, name, p, sizeof(p));
  return file_exists(p);
}

static int db_read_version(const struct apkg_options *opt, const char *name,
                           char *ver, size_t cap) {
  char dir[APKG_MAX_PATH];
  char path[APKG_MAX_PATH];
  uint8_t *buf = NULL;
  size_t len = 0;
  char *nl;

  db_pkg_dir(opt, name, dir, sizeof(dir));
  join_path(path, sizeof(path), dir, "version");
  if (read_file_all(path, &buf, &len) != 0)
    return -1;
  if (len >= cap) {
    free(buf);
    return -1;
  }
  memcpy(ver, buf, len);
  ver[len] = '\0';
  nl = strchr(ver, '\n');
  if (nl)
    *nl = '\0';
  free(buf);
  return 0;
}

static int db_write_installed(const struct apkg_options *opt,
                              const struct apkg_manifest *m,
                              const uint8_t *manifest_bytes,
                              size_t manifest_len) {
  char dir[APKG_MAX_PATH];
  char path[APKG_MAX_PATH];
  char files_path[APKG_MAX_PATH];
  char ver_path[APKG_MAX_PATH];
  FILE *f;
  size_t i;

  db_pkg_dir(opt, m->name, dir, sizeof(dir));
  if (mkdir_p(dir, 0755) != 0)
    return -1;

  join_path(path, sizeof(path), dir, "manifest");
  if (write_file_all(path, manifest_bytes, manifest_len) != 0)
    return -1;
  join_path(ver_path, sizeof(ver_path), dir, "version");
  if (write_file_all(ver_path, m->version, strlen(m->version)) != 0)
    return -1;

  join_path(files_path, sizeof(files_path), dir, "files.list");
  f = fopen(files_path, "wb");
  if (f == NULL)
    return -1;
  for (i = 0; i < m->file_count; i++) {
    const char *t = (m->files[i].type == APKG_FILE_DIR)   ? "d"
                    : (m->files[i].type == APKG_FILE_SYM) ? "l"
                                                          : "f";
    fprintf(f, "%s %s\n", t, m->files[i].path);
  }
  if (fclose(f) != 0)
    return -1;
  (void)path;
  return 0;
}

static int db_remove_record(const struct apkg_options *opt, const char *name) {
  char dir[APKG_MAX_PATH];
  char p[APKG_MAX_PATH];
  db_pkg_dir(opt, name, dir, sizeof(dir));
  join_path(p, sizeof(p), dir, "manifest");
  unlink(p);
  join_path(p, sizeof(p), dir, "version");
  unlink(p);
  join_path(p, sizeof(p), dir, "files.list");
  unlink(p);
  rmdir(dir);
  return 0;
}

static int rm_rf(const char *path) {
  DIR *d;
  struct dirent *de;
  char child[APKG_MAX_PATH];
  struct stat st;

  if (lstat(path, &st) != 0)
    return 0;
  if (!S_ISDIR(st.st_mode))
    return unlink(path);
  d = opendir(path);
  if (d == NULL)
    return -1;
  while ((de = readdir(d)) != NULL) {
    if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
      continue;
    join_path(child, sizeof(child), path, de->d_name);
    if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode))
      rm_rf(child);
    else
      unlink(child);
  }
  closedir(d);
  return rmdir(path);
}

static int ensure_parent_dir(const char *path) {
  char tmp[APKG_MAX_PATH];
  char *sl;
  strncpy(tmp, path, sizeof(tmp) - 1);
  tmp[sizeof(tmp) - 1] = '\0';
  sl = strrchr(tmp, '/');
  if (sl == NULL)
    return 0;
  if (sl == tmp)
    return 0;
  *sl = '\0';
  return mkdir_p(tmp, 0755);
}

static int backup_file(const struct apkg_options *opt, const char *name,
                       const char *relpath) {
  char src[APKG_MAX_PATH];
  char bdir[APKG_MAX_PATH];
  char dst[APKG_MAX_PATH];
  struct stat st;

  join_path(src, sizeof(src), opt->root, relpath);
  if (lstat(src, &st) != 0)
    return 0; /* nothing to backup */
  join_path3(bdir, sizeof(bdir), opt->db, "prev", name);
  join_path(dst, sizeof(dst), bdir, relpath);
  if (mkdir_p(bdir, 0755) != 0)
    return -1;
  if (ensure_parent_dir(dst) != 0)
    return -1;
  if (S_ISDIR(st.st_mode))
    return mkdir_p(dst, 0755);
  if (S_ISLNK(st.st_mode)) {
    char target[APKG_MAX_PATH];
    ssize_t n = readlink(src, target, sizeof(target) - 1);
    if (n < 0)
      return -1;
    target[n] = '\0';
    unlink(dst);
    return symlink(target, dst);
  }
  return copy_file(src, dst, st.st_mode & 07777);
}

static int restore_backup(const struct apkg_options *opt, const char *name) {
  char bdir[APKG_MAX_PATH];
  /* best-effort: copy prev files back */
  /* For simplicity, we restore by walking backup dir. */
  /* Implementation below in restore_backup_walk. */
  join_path3(bdir, sizeof(bdir), opt->db, "prev", name);
  if (!file_exists(bdir))
    return -1;
  return 0;
}

static void db_prev_pkg_path(const struct apkg_options *opt, const char *name,
                             char *out, size_t cap) {
  char dir[APKG_MAX_PATH];
  char fname[APKG_MAX_PATH];
  join_path(dir, sizeof(dir), opt->db, "prev");
  snprintf(fname, sizeof(fname), "%s.apkg", name);
  join_path(out, cap, dir, fname);
}

static int db_save_prev(const struct apkg_options *opt, const char *name,
                        const char *pkg_path) {
  char prev_dir[APKG_MAX_PATH];
  char dst[APKG_MAX_PATH];
  join_path(prev_dir, sizeof(prev_dir), opt->db, "prev");
  if (mkdir_p(prev_dir, 0755) != 0)
    return -1;
  db_prev_pkg_path(opt, name, dst, sizeof(dst));
  return copy_file(pkg_path, dst, 0644);
}

static const char *pkg_basename(const char *path) {
  const char *s = strrchr(path, '/');
  return s ? s + 1 : path;
}

static int find_installed_package_path(const struct apkg_options *opt,
                                       const char *name, char *out,
                                       size_t cap) {
  /* Not stored by default; rollback uses prev package. */
  (void)opt;
  (void)name;
  (void)out;
  (void)cap;
  return -1;
}

static int uninstall_files(const struct apkg_options *opt, const char *name) {
  char dir[APKG_MAX_PATH];
  char list_path[APKG_MAX_PATH];
  FILE *f;
  char line[APKG_MAX_PATH + 8];
  /* collect lines then remove in reverse order */
  char (*paths)[APKG_MAX_PATH + 2] = NULL;
  size_t count = 0, cap = 0;
  size_t i;

  db_pkg_dir(opt, name, dir, sizeof(dir));
  join_path(list_path, sizeof(list_path), dir, "files.list");
  f = fopen(list_path, "rb");
  if (f == NULL)
    return -1;
  while (fgets(line, sizeof(line), f) != NULL) {
    size_t l = strlen(line);
    while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r'))
      line[--l] = '\0';
    if (l < 3)
      continue;
    if (count == cap) {
      size_t ncap = cap ? cap * 2 : 32;
      char (*np)[APKG_MAX_PATH + 2] = (char (*)[APKG_MAX_PATH + 2])
          realloc(paths, ncap * (APKG_MAX_PATH + 2));
      if (np == NULL) {
        fclose(f);
        free(paths);
        return -1;
      }
      paths = np;
      cap = ncap;
    }
    strncpy(paths[count], line, APKG_MAX_PATH + 1);
    paths[count][APKG_MAX_PATH + 1] = '\0';
    count++;
  }
  fclose(f);

  for (i = count; i > 0; i--) {
    char *ln = paths[i - 1];
    char *sp = strchr(ln, ' ');
    char full[APKG_MAX_PATH];
    if (sp == NULL)
      continue;
    *sp = '\0';
    join_path(full, sizeof(full), opt->root, sp + 1);
    if (ln[0] == 'd')
      rmdir(full); /* may fail if not empty; ok */
    else
      unlink(full);
  }
  free(paths);
  return 0;
}

static int extract_package(const struct apkg_options *opt,
                           const struct loaded_pkg *pkg) {
  size_t off = 0;
  for (;;) {
    struct apkg_tar_entry te;
    const uint8_t *tdata = NULL;
    int rc = apkg_tar_next(pkg->payload_bytes, (size_t)pkg->hdr.payload_size,
                           &off, &te, &tdata);
    if (rc == 1)
      break;
    if (rc != 0)
      return -1;

    if (te.typeflag == '5') {
      char path[APKG_MAX_PATH];
      char name[APKG_MAX_PATH];
      strncpy(name, te.name, sizeof(name) - 1);
      name[sizeof(name) - 1] = '\0';
      if (strlen(name) > 0 && name[strlen(name) - 1] == '/')
        name[strlen(name) - 1] = '\0';
      join_path(path, sizeof(path), opt->root, name);
      if (mkdir_p(path, te.mode & 07777) != 0)
        return -1;
    } else if (te.typeflag == '2') {
      char path[APKG_MAX_PATH];
      join_path(path, sizeof(path), opt->root, te.name);
      if (ensure_parent_dir(path) != 0)
        return -1;
      unlink(path);
      if (symlink(te.linkname, path) != 0)
        return -1;
    } else if (te.typeflag == '0') {
      char path[APKG_MAX_PATH];
      char tmpp[APKG_MAX_PATH];
      FILE *f;
      join_path(path, sizeof(path), opt->root, te.name);
      if (ensure_parent_dir(path) != 0)
        return -1;
      snprintf(tmpp, sizeof(tmpp), "%s.tmp", path);
      f = fopen(tmpp, "wb");
      if (f == NULL)
        return -1;
      if (te.size > 0 && fwrite(tdata, 1, (size_t)te.size, f) != te.size) {
        fclose(f);
        unlink(tmpp);
        return -1;
      }
      if (fflush(f) != 0) {
        fclose(f);
        unlink(tmpp);
        return -1;
      }
      if (fclose(f) != 0) {
        unlink(tmpp);
        return -1;
      }
      chmod(tmpp, te.mode & 07777);
      if (rename(tmpp, path) != 0) {
        unlink(tmpp);
        return -1;
      }
    } else {
      return -1;
    }
  }
  return 0;
}

static int parse_u64_local(const char *s, uint64_t *out) {
  uint64_t v = 0;
  size_t i;
  if (s == NULL || s[0] == '\0')
    return -1;
  for (i = 0; s[i] != '\0'; i++) {
    if (s[i] < '0' || s[i] > '9')
      return -1;
    if (v > (UINT64_MAX - (uint64_t)(s[i] - '0')) / 10)
      return -1;
    v = v * 10 + (uint64_t)(s[i] - '0');
  }
  *out = v;
  return 0;
}

static int repo_is_https(const struct apkg_options *opt) {
  return opt->repo != NULL && strncmp(opt->repo, "https://", 8) == 0;
}

struct https_repo {
  char host[256];
  char base_path[512];
  uint16_t port;
};

static int parse_https_repo(const char *repo, struct https_repo *out) {
  const char *p;
  const char *host_start;
  const char *host_end;
  const char *path_start;
  size_t host_len;
  unsigned long port = 443;

  if (repo == NULL || strncmp(repo, "https://", 8) != 0)
    return -1;
  memset(out, 0, sizeof(*out));
  host_start = repo + 8;
  if (*host_start == '\0')
    return -1;

  path_start = strchr(host_start, '/');
  host_end = path_start ? path_start : host_start + strlen(host_start);

  {
    const char *colon = NULL;
    const char *q;
    for (q = host_start; q < host_end; q++) {
      if (*q == ':')
        colon = q;
    }
    if (colon != NULL) {
      char pbuf[16];
      size_t plen = (size_t)(host_end - colon - 1);
      char *endp = NULL;
      if (plen == 0 || plen >= sizeof(pbuf))
        return -1;
      memcpy(pbuf, colon + 1, plen);
      pbuf[plen] = '\0';
      port = strtoul(pbuf, &endp, 10);
      if (endp == NULL || *endp != '\0' || port == 0 || port > 65535)
        return -1;
      host_end = colon;
    }
  }

  host_len = (size_t)(host_end - host_start);
  if (host_len == 0 || host_len >= sizeof(out->host))
    return -1;
  memcpy(out->host, host_start, host_len);
  out->host[host_len] = '\0';
  out->port = (uint16_t)port;

  if (path_start == NULL || path_start[0] == '\0') {
    strncpy(out->base_path, "/", sizeof(out->base_path) - 1);
  } else {
    size_t path_len = strlen(path_start);
    if (path_len >= sizeof(out->base_path))
      return -1;
    memcpy(out->base_path, path_start, path_len + 1);
    while (path_len > 1 && out->base_path[path_len - 1] == '/') {
      out->base_path[path_len - 1] = '\0';
      path_len--;
    }
  }
  (void)p;
  return 0;
}

static int https_fetch_repo_file(const struct apkg_options *opt,
                                 const char *name, uint8_t **out,
                                 size_t *out_len, size_t expected_size) {
  struct https_repo repo;
  struct atto_tls_config cfg;
  struct atto_https_response resp;
  char path[768];
  uint8_t *buf;
  size_t cap;
  int n;
  int rc;

  if (parse_https_repo(opt->repo, &repo) != 0) {
    warnx("invalid https repository URL: %s", opt->repo);
    return -1;
  }

  if (strcmp(repo.base_path, "/") == 0)
    n = snprintf(path, sizeof(path), "/%s", name);
  else
    n = snprintf(path, sizeof(path), "%s/%s", repo.base_path, name);
  if (n < 0 || (size_t)n >= sizeof(path)) {
    warnx("https path too long");
    return -1;
  }

  cap = expected_size > 0 ? expected_size + 16 : 1024 * 1024;
  buf = (uint8_t *)malloc(cap);
  if (buf == NULL) {
    warnx("out of memory fetching %s", name);
    return -1;
  }
  memset(buf, 0, cap);

  memset(&cfg, 0, sizeof(cfg));
  cfg.ca_path = opt->ca_path != NULL ? opt->ca_path : APKG_DEFAULT_CA;
  cfg.connect_host = opt->connect_host != NULL ? opt->connect_host : repo.host;
  cfg.sni_host = repo.host;
  cfg.path = path;
  cfg.port = repo.port;

  rc = atto_https_get(&cfg, (char *)buf, cap, &resp);
  if (rc != ATTO_TLS_OK) {
    warnx("https fetch failed for %s: %s", name, atto_tls_error_name(rc));
    free(buf);
    return -1;
  }
  if (resp.status != 200) {
    warnx("https fetch failed for %s: HTTP %d", name, resp.status);
    free(buf);
    return -1;
  }
  if (expected_size > 0 && resp.body_len != expected_size) {
    warnx("https fetch size mismatch for %s: got %lu expected %lu", name,
          (unsigned long)resp.body_len, (unsigned long)expected_size);
    free(buf);
    return -1;
  }
  if (resp.body_len + 1 > cap) {
    /* body_len includes bytes seen; buffer may have been too small. */
    warnx("https fetch too large for %s", name);
    free(buf);
    return -1;
  }

  *out = buf;
  *out_len = resp.body_len;
  return 0;
}

static int fetch_repo_file(const struct apkg_options *opt, const char *name,
                           uint8_t **out, size_t *out_len,
                           size_t expected_size) {
  char path[APKG_MAX_PATH];

  if (repo_is_https(opt))
    return https_fetch_repo_file(opt, name, out, out_len, expected_size);
  join_path(path, sizeof(path), opt->repo, name);
  return read_file_all(path, out, out_len);
}

static int fetch_repo_file_to_path(const struct apkg_options *opt,
                                   const char *name, const char *dest_path,
                                   size_t expected_size) {
  uint8_t *buf = NULL;
  size_t len = 0;
  int rc;

  if (fetch_repo_file(opt, name, &buf, &len, expected_size) != 0)
    return -1;
  rc = write_file_all(dest_path, buf, len);
  free(buf);
  return rc;
}

static int read_index(const struct apkg_options *opt, char **out_text) {
  uint8_t *buf = NULL;
  size_t len = 0;

  if (fetch_repo_file(opt, "index", &buf, &len, 0) != 0)
    return -1;
  *out_text = (char *)buf;
  return 0;
}

static int verify_index(const struct apkg_options *opt, const char *index_text,
                        size_t len) {
  uint8_t *sig = NULL;
  size_t sig_len = 0;
  uint8_t pk[32];

  if (opt->insecure_no_verify) {
    warnx("WARNING: index signature verification disabled "
          "(--insecure-no-verify)");
    return 0;
  }
  if (fetch_repo_file(opt, "index.sig", &sig, &sig_len, 64) != 0) {
    warnx("cannot read index.sig");
    return -1;
  }
  if (sig_len != 64) {
    free(sig);
    warnx("bad index.sig size");
    return -1;
  }
  if (load_pubkey(opt, pk) != 0) {
    free(sig);
    warnx("no trusted public key for index");
    return -1;
  }
  if (atto_ed25519_verify(pk, index_text, len, sig) != 0) {
    free(sig);
    warnx("index signature verification failed");
    return -1;
  }
  free(sig);
  return 0;
}

struct index_entry {
  char name[APKG_MAX_NAME];
  char version[APKG_MAX_VERSION];
  char arch[APKG_MAX_ARCH];
  char file[APKG_MAX_PATH];
  char sha256[65];
  uint64_t size;
  char deps[256];
};

static int parse_index(const char *text, struct index_entry *entries,
                       size_t max_entries, size_t *count) {
  const char *p = text;
  char line[1024];
  size_t n = 0;
  int saw = 0;

  *count = 0;
  while (*p != '\0') {
    size_t l = 0;
    while (p[l] != '\0' && p[l] != '\n')
      l++;
    if (l >= sizeof(line))
      return -1;
    memcpy(line, p, l);
    line[l] = '\0';
    p += l;
    if (*p == '\n')
      p++;
    if (line[0] == '\0')
      continue;
    if (!saw) {
      if (strcmp(line, APKG_INDEX_FMT) != 0)
        return -1;
      saw = 1;
      continue;
    }
    if (strncmp(line, "pkg ", 4) == 0) {
      struct index_entry *e;
      char *s = line + 4;
      char *tok[7];
      int t = 0;
      /* pkg name version arch file sha256 size deps */
      while (*s != '\0' && t < 7) {
        tok[t++] = s;
        while (*s != '\0' && *s != ' ')
          s++;
        if (*s == ' ') {
          *s = '\0';
          s++;
        }
      }
      if (t < 6)
        return -1;
      if (n >= max_entries)
        return -1;
      e = &entries[n++];
      memset(e, 0, sizeof(*e));
      strncpy(e->name, tok[0], sizeof(e->name) - 1);
      strncpy(e->version, tok[1], sizeof(e->version) - 1);
      strncpy(e->arch, tok[2], sizeof(e->arch) - 1);
      strncpy(e->file, tok[3], sizeof(e->file) - 1);
      strncpy(e->sha256, tok[4], sizeof(e->sha256) - 1);
      parse_u64_local(tok[5], &e->size);
      if (t >= 7 && strcmp(tok[6], "-") != 0)
        strncpy(e->deps, tok[6], sizeof(e->deps) - 1);
    } else {
      return -1;
    }
  }
  *count = n;
  return saw ? 0 : -1;
}

static const struct index_entry *index_find(const struct index_entry *entries,
                                            size_t count, const char *name) {
  const struct index_entry *best = NULL;
  size_t i;
  for (i = 0; i < count; i++) {
    if (strcmp(entries[i].name, name) == 0) {
      if (best == NULL ||
          apkg_version_cmp(entries[i].version, best->version) > 0)
        best = &entries[i];
    }
  }
  return best;
}

static const struct index_entry *
index_find_version(const struct index_entry *entries, size_t count,
                   const char *name, const char *version) {
  size_t i;
  for (i = 0; i < count; i++) {
    if (strcmp(entries[i].name, name) == 0 &&
        strcmp(entries[i].version, version) == 0)
      return &entries[i];
  }
  return NULL;
}

static int load_verified_index(const struct apkg_options *opt,
                               struct index_entry *entries, size_t max_entries,
                               size_t *count) {
  char *text = NULL;
  size_t len;
  int rc;

  if (read_index(opt, &text) != 0) {
    warnx("cannot read repository index at %s/index", opt->repo);
    return -1;
  }
  len = strlen(text);
  if (verify_index(opt, text, len) != 0) {
    free(text);
    return -1;
  }
  rc = parse_index(text, entries, max_entries, count);
  free(text);
  return rc;
}

static int install_from_file(const struct apkg_options *opt,
                             const char *pkg_path, int is_upgrade);

static int resolve_and_install(const struct apkg_options *opt, const char *name,
                               struct index_entry *entries, size_t entry_count,
                               char visiting[][APKG_MAX_NAME],
                               size_t *visiting_count, int is_upgrade) {
  const struct index_entry *e;
  char pkg_path[APKG_MAX_PATH];
  char depbuf[256];
  char *p;
  size_t i;

  for (i = 0; i < *visiting_count; i++) {
    if (strcmp(visiting[i], name) == 0) {
      warnx("dependency cycle detected at %s", name);
      return -1;
    }
  }

  e = index_find(entries, entry_count, name);
  if (e == NULL) {
    warnx("package not found in index: %s", name);
    return -1;
  }

  if (db_is_installed(opt, name)) {
    char have[APKG_MAX_VERSION];
    if (db_read_version(opt, name, have, sizeof(have)) == 0) {
      if (strcmp(have, e->version) == 0)
        return 0; /* already installed */
      if (!is_upgrade) {
        warnx("package %s already installed (%s); use upgrade", name, have);
        return -1;
      }
    }
  }

  /* resolve deps */
  strncpy(depbuf, e->deps, sizeof(depbuf) - 1);
  depbuf[sizeof(depbuf) - 1] = '\0';
  p = depbuf;
  strncpy(visiting[*visiting_count], name, APKG_MAX_NAME - 1);
  visiting[*visiting_count][APKG_MAX_NAME - 1] = '\0';
  (*visiting_count)++;

  while (*p != '\0') {
    char *tok = p;
    char *colon;
    char dep_name[APKG_MAX_NAME];
    char dep_op[3] = "";
    char dep_ver[APKG_MAX_VERSION] = "";
    char have[APKG_MAX_VERSION];

    while (*p != '\0' && *p != ',')
      p++;
    if (*p == ',') {
      *p = '\0';
      p++;
    }
    if (tok[0] == '\0')
      continue;
    /* tok format: name or name>=ver or name=ver (we use name>=ver encoded as
     * name:op:ver in index deps?) */
    /* our index stores deps as "name op ver" joined by commas was not possible
       because of spaces. Actually mkindex joins with commas and each dep was
       "name op version" - spaces break our parser. So we encode deps as
       name>=1.2.3 or just name. */
    memset(dep_name, 0, sizeof(dep_name));
    strncpy(dep_name, tok, sizeof(dep_name) - 1);
    /* parse op */
    {
      char *ge = strstr(dep_name, ">=");
      char *le = strstr(dep_name, "<=");
      char *eq = strchr(dep_name, '=');
      char *oppos = NULL;
      const char *opstr = NULL;
      if (ge) {
        oppos = ge;
        opstr = ">=";
      } else if (le) {
        oppos = le;
        opstr = "<=";
      } else if (eq) {
        oppos = eq;
        opstr = "=";
      }
      if (oppos && opstr) {
        strncpy(dep_op, opstr, sizeof(dep_op) - 1);
        strncpy(dep_ver, oppos + strlen(opstr), sizeof(dep_ver) - 1);
        *oppos = '\0';
      }
    }

    if (db_is_installed(opt, dep_name)) {
      if (db_read_version(opt, dep_name, have, sizeof(have)) == 0) {
        if (dep_op[0] != '\0' && !apkg_dep_satisfied(have, dep_op, dep_ver)) {
          warnx("dependency conflict: %s needs %s %s %s but %s installed", name,
                dep_name, dep_op, dep_ver, have);
          (*visiting_count)--;
          return -1;
        }
        continue; /* satisfied */
      }
    }

    /* find in index */
    {
      const struct index_entry *de = index_find(entries, entry_count, dep_name);
      if (de == NULL) {
        warnx("missing dependency: %s requires %s", name, dep_name);
        (*visiting_count)--;
        return -1;
      }
      if (dep_op[0] != '\0' &&
          !apkg_dep_satisfied(de->version, dep_op, dep_ver)) {
        warnx("dependency conflict: %s requires %s %s %s but index has %s",
              name, dep_name, dep_op, dep_ver, de->version);
        (*visiting_count)--;
        return -1;
      }
      if (resolve_and_install(opt, dep_name, entries, entry_count, visiting,
                              visiting_count, is_upgrade) != 0) {
        (*visiting_count)--;
        return -1;
      }
    }
  }

  (*visiting_count)--;

  if (repo_is_https(opt)) {
    uint8_t *buf = NULL;
    size_t len = 0;
    uint8_t h[32];
    char hh[65];
    const char *tmp_path = "/tmp/apkg-fetch.apkg";
    int rc;

    mkdir_p("/tmp", 0755);
    if (fetch_repo_file(opt, e->file, &buf, &len, (size_t)e->size) != 0) {
      warnx("cannot fetch %s", e->file);
      return -1;
    }
    atto_sha256(buf, len, h);
    apkg_hex_encode(h, 32, hh, sizeof(hh));
    if (strcmp(hh, e->sha256) != 0) {
      free(buf);
      warnx("repository package hash mismatch: %s", e->file);
      return -1;
    }
    rc = write_file_all(tmp_path, buf, len);
    free(buf);
    if (rc != 0) {
      warnx("cannot write %s", tmp_path);
      return -1;
    }
    rc = install_from_file(opt, tmp_path, is_upgrade);
    unlink(tmp_path);
    return rc;
  }

  join_path(pkg_path, sizeof(pkg_path), opt->repo, e->file);
  /* verify package hash from index */
  {
    uint8_t *buf = NULL;
    size_t len = 0;
    uint8_t h[32];
    char hh[65];
    if (read_file_all(pkg_path, &buf, &len) != 0) {
      warnx("cannot read %s", pkg_path);
      return -1;
    }
    atto_sha256(buf, len, h);
    apkg_hex_encode(h, 32, hh, sizeof(hh));
    free(buf);
    if (strcmp(hh, e->sha256) != 0) {
      warnx("repository package hash mismatch: %s", pkg_path);
      return -1;
    }
  }

  return install_from_file(opt, pkg_path, is_upgrade);
}

static int install_from_file(const struct apkg_options *opt,
                             const char *pkg_path, int is_upgrade) {
  struct loaded_pkg *pkg = NULL;
  char installed_ver[APKG_MAX_VERSION];
  int was_installed = 0;
  char prev_pkg[APKG_MAX_PATH];
  char dbdir[APKG_MAX_PATH];
  char pkg_copy[APKG_MAX_PATH];

  pkg = (struct loaded_pkg *)calloc(1, sizeof(*pkg));
  if (pkg == NULL)
    return -1;
  if (load_package(pkg_path, opt, pkg) != 0) {
    loaded_pkg_free(pkg);
    free(pkg);
    return -1;
  }

  if (db_is_installed(opt, pkg->manifest.name)) {
    was_installed = 1;
    if (db_read_version(opt, pkg->manifest.name, installed_ver,
                        sizeof(installed_ver)) != 0)
      installed_ver[0] = '\0';
    if (!is_upgrade) {
      warnx("%s is already installed (%s)", pkg->manifest.name, installed_ver);
      loaded_pkg_free(pkg);
      return -1;
    }
    /* save previous package for rollback */
    db_pkg_dir(opt, pkg->manifest.name, dbdir, sizeof(dbdir));
    join_path(pkg_copy, sizeof(pkg_copy), dbdir, "package.apkg");
    db_prev_pkg_path(opt, pkg->manifest.name, prev_pkg, sizeof(prev_pkg));
    {
      char prev_dir[APKG_MAX_PATH];
      join_path(prev_dir, sizeof(prev_dir), opt->db, "prev");
      mkdir_p(prev_dir, 0755);
    }
    if (file_exists(pkg_copy)) {
      copy_file(pkg_copy, prev_pkg, 0644);
    }

    /* uninstall old files (keep DB until new one written) */
    if (uninstall_files(opt, pkg->manifest.name) != 0) {
      warnx("warning: failed to remove some old files for %s",
            pkg->manifest.name);
    }
    db_remove_record(opt, pkg->manifest.name);
  }

  /* ensure dirs */
  {
    char inst[APKG_MAX_PATH];
    join_path(inst, sizeof(inst), opt->db, "installed");
    mkdir_p(inst, 0755);
    mkdir_p(opt->root, 0755);
  }

  /* extract */
  if (extract_package(opt, pkg) != 0) {
    warnx("failed to extract %s (filesystem may have partial files; DB not "
          "committed)",
          pkg->manifest.name);
    loaded_pkg_free(pkg);
    free(pkg);
    return -1;
  }

  /* commit DB */
  if (db_write_installed(opt, &pkg->manifest, pkg->manifest_bytes,
                         (size_t)pkg->hdr.manifest_size) != 0) {
    warnx("failed to write package DB for %s", pkg->manifest.name);
    loaded_pkg_free(pkg);
    free(pkg);
    return -1;
  }
  /* store package copy for rollback */
  db_pkg_dir(opt, pkg->manifest.name, dbdir, sizeof(dbdir));
  join_path(pkg_copy, sizeof(pkg_copy), dbdir, "package.apkg");
  copy_file(pkg_path, pkg_copy, 0644);

  printf("%s %s %s\n", was_installed ? "upgraded" : "installed",
         pkg->manifest.name, pkg->manifest.version);
  loaded_pkg_free(pkg);
  free(pkg);
  return 0;
}

static int cmd_list(const struct apkg_options *opt) {
  char dir[APKG_MAX_PATH];
  DIR *d;
  struct dirent *de;

  join_path(dir, sizeof(dir), opt->db, "installed");
  d = opendir(dir);
  if (d == NULL) {
    /* no DB is fine */
    return 0;
  }
  while ((de = readdir(d)) != NULL) {
    char ver[APKG_MAX_VERSION];
    if (de->d_name[0] == '.')
      continue;
    if (db_read_version(opt, de->d_name, ver, sizeof(ver)) == 0)
      printf("%s %s\n", de->d_name, ver);
    else
      printf("%s ?\n", de->d_name);
  }
  closedir(d);
  return 0;
}

static int cmd_search(const struct apkg_options *opt, const char *pattern) {
  struct index_entry *entries = NULL;
  size_t count = 0;
  size_t i;

  entries = (struct index_entry *)calloc(128, sizeof(*entries));
  if (entries == NULL)
    return -1;
  if (load_verified_index(opt, entries, 128, &count) != 0) {
    free(entries);
    return -1;
  }
  for (i = 0; i < count; i++) {
    if (pattern == NULL || strstr(entries[i].name, pattern) != NULL ||
        strstr(entries[i].version, pattern) != NULL) {
      printf("%s %s (%s)\n", entries[i].name, entries[i].version,
             entries[i].arch);
    }
  }
  free(entries);
  return 0;
}

static int cmd_remove(const struct apkg_options *opt, const char *name) {
  if (!db_is_installed(opt, name)) {
    warnx("%s is not installed", name);
    return -1;
  }
  if (uninstall_files(opt, name) != 0) {
    warnx("warning: some files could not be removed for %s", name);
  }
  db_remove_record(opt, name);
  printf("removed %s\n", name);
  return 0;
}

static int cmd_install(const struct apkg_options *opt, const char *arg,
                       int is_upgrade) {
  /* if it's a file path */
  if (strchr(arg, '/') != NULL || strstr(arg, ".apkg") != NULL) {
    if (file_exists(arg))
      return install_from_file(opt, arg, is_upgrade);
  }

  {
    struct index_entry *entries = NULL;
    size_t count = 0;
    char visiting[32][APKG_MAX_NAME];
    size_t visiting_count = 0;
    int rc;

    entries = (struct index_entry *)calloc(128, sizeof(*entries));
    if (entries == NULL)
      return -1;
    if (load_verified_index(opt, entries, 128, &count) != 0) {
      free(entries);
      return -1;
    }
    rc = resolve_and_install(opt, arg, entries, count, visiting,
                             &visiting_count, is_upgrade);
    free(entries);
    return rc;
  }
}

static int cmd_upgrade(const struct apkg_options *opt, const char *name) {
  struct index_entry *entries = NULL;
  size_t count = 0;
  int rc;

  entries = (struct index_entry *)calloc(128, sizeof(*entries));
  if (entries == NULL)
    return -1;
  if (load_verified_index(opt, entries, 128, &count) != 0) {
    free(entries);
    return -1;
  }

  if (name != NULL) {
    char visiting[32][APKG_MAX_NAME];
    size_t visiting_count = 0;
    rc = resolve_and_install(opt, name, entries, count, visiting,
                             &visiting_count, 1);
    free(entries);
    return rc;
  }

  /* upgrade all installed */
  {
    char dir[APKG_MAX_PATH];
    DIR *d;
    struct dirent *de;
    rc = 0;
    join_path(dir, sizeof(dir), opt->db, "installed");
    d = opendir(dir);
    if (d == NULL) {
      free(entries);
      return 0;
    }
    while ((de = readdir(d)) != NULL) {
      char visiting[32][APKG_MAX_NAME];
      size_t visiting_count = 0;
      const struct index_entry *e;
      char have[APKG_MAX_VERSION];
      if (de->d_name[0] == '.')
        continue;
      e = index_find(entries, count, de->d_name);
      if (e == NULL)
        continue;
      if (db_read_version(opt, de->d_name, have, sizeof(have)) == 0) {
        if (apkg_version_cmp(e->version, have) <= 0)
          continue;
      }
      if (resolve_and_install(opt, de->d_name, entries, count, visiting,
                              &visiting_count, 1) != 0)
        rc = -1;
    }
    closedir(d);
    free(entries);
    return rc;
  }
}

static int cmd_rollback(const struct apkg_options *opt, const char *name) {
  char prev[APKG_MAX_PATH];
  db_prev_pkg_path(opt, name, prev, sizeof(prev));
  if (!file_exists(prev)) {
    warnx("no previous version available for %s", name);
    return -1;
  }
  return install_from_file(opt, prev, 1);
}

static void usage(void) {
  fprintf(
      stderr,
      "usage: apkg [--root DIR] [--db DIR] [--repo URL|DIR] [--ca FILE]\n"
      "            [--connect-host HOST] [--pubkey HEX] [--pubkey-file PATH]\n"
      "            [--insecure-no-verify]\n"
      "            <install|remove|upgrade|list|search|rollback> [arg]\n");
  exit(2);
}

int main(int argc, char **argv) {
  struct apkg_options opt;
  int i = 1;
  const char *cmd;
  const char *arg = NULL;

  memset(&opt, 0, sizeof(opt));
  opt.root = APKG_DEFAULT_ROOT;
  opt.db = APKG_DEFAULT_DB;
  opt.repo = APKG_DEFAULT_REPO;
  opt.ca_path = APKG_DEFAULT_CA;

  while (i < argc && argv[i][0] == '-') {
    if (strcmp(argv[i], "--root") == 0 && i + 1 < argc) {
      opt.root = argv[++i];
    } else if (strcmp(argv[i], "--db") == 0 && i + 1 < argc) {
      opt.db = argv[++i];
    } else if (strcmp(argv[i], "--repo") == 0 && i + 1 < argc) {
      opt.repo = argv[++i];
    } else if (strcmp(argv[i], "--ca") == 0 && i + 1 < argc) {
      opt.ca_path = argv[++i];
    } else if (strcmp(argv[i], "--connect-host") == 0 && i + 1 < argc) {
      opt.connect_host = argv[++i];
    } else if (strcmp(argv[i], "--pubkey") == 0 && i + 1 < argc) {
      opt.pubkey_hex = argv[++i];
    } else if (strcmp(argv[i], "--pubkey-file") == 0 && i + 1 < argc) {
      /* read in main context: set env-like static not needed; just load */
      static char pkbuf[256];
      FILE *f = fopen(argv[++i], "rb");
      size_t n;
      if (f == NULL)
        die("cannot read pubkey file");
      n = fread(pkbuf, 1, sizeof(pkbuf) - 1, f);
      fclose(f);
      while (n > 0 && (pkbuf[n - 1] == '\n' || pkbuf[n - 1] == '\r' ||
                       pkbuf[n - 1] == ' '))
        n--;
      pkbuf[n] = '\0';
      opt.pubkey_hex = pkbuf;
    } else if (strcmp(argv[i], "--insecure-no-verify") == 0) {
      opt.insecure_no_verify = 1;
    } else
      usage();
    i++;
  }

  if (i >= argc)
    usage();
  cmd = argv[i++];
  if (i < argc)
    arg = argv[i++];

  if (strcmp(cmd, "list") == 0)
    return cmd_list(&opt) == 0 ? 0 : 1;
  if (strcmp(cmd, "search") == 0)
    return cmd_search(&opt, arg) == 0 ? 0 : 1;
  if (strcmp(cmd, "install") == 0) {
    if (arg == NULL)
      usage();
    return cmd_install(&opt, arg, 0) == 0 ? 0 : 1;
  }
  if (strcmp(cmd, "remove") == 0) {
    if (arg == NULL)
      usage();
    return cmd_remove(&opt, arg) == 0 ? 0 : 1;
  }
  if (strcmp(cmd, "upgrade") == 0)
    return cmd_upgrade(&opt, arg) == 0 ? 0 : 1;
  if (strcmp(cmd, "rollback") == 0) {
    if (arg == NULL)
      usage();
    return cmd_rollback(&opt, arg) == 0 ? 0 : 1;
  }

  usage();
  return 2;
}
