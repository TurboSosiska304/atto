/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void fail(const char *msg) {
  write(1, "security: FAIL ", 15);
  puts(msg);
  exit(1);
}

static void check_caps_root(void) {
  struct atto_cap_set caps;

  if (atto_capget(&caps) != 0)
    fail("capget");
  if ((caps.effective & ATTO_CAP_BIT(ATTO_CAP_SETUID)) == 0)
    fail("root missing CAP_SETUID");
  if ((caps.effective & ATTO_CAP_BIT(ATTO_CAP_SYS_ADMIN)) == 0)
    fail("root missing CAP_SYS_ADMIN");
  if ((caps.permitted & ATTO_CAP_BIT(ATTO_CAP_SETUID)) == 0)
    fail("root missing permitted CAP_SETUID");
  puts("security: root caps ok");
}

static void check_rlimits_lowering(void) {
  struct rlimit lim;
  struct rlimit tight;

  if (getrlimit(RLIMIT_NOFILE, &lim) != 0)
    fail("getrlimit NOFILE");
  if (lim.rlim_cur == 0 || lim.rlim_max == 0)
    fail("NOFILE zero");

  tight.rlim_cur = 4;
  tight.rlim_max = lim.rlim_max;
  if (setrlimit(RLIMIT_NOFILE, &tight) != 0)
    fail("lower NOFILE");
  if (getrlimit(RLIMIT_NOFILE, &lim) != 0)
    fail("getrlimit NOFILE after lower");
  if (lim.rlim_cur != 4)
    fail("NOFILE cur not lowered");
  puts("security: rlimit lower ok");
}

static void check_nofile_enforced(void) {
  struct rlimit lim;
  int fds[8];
  int i;
  int ok_count = 0;
  int saw_emfile = 0;

  lim.rlim_cur = 5;
  lim.rlim_max = 5;
  if (setrlimit(RLIMIT_NOFILE, &lim) != 0)
    fail("setrlimit NOFILE=5");

  for (i = 0; i < 8; i++)
    fds[i] = -1;

  for (i = 0; i < 8; i++) {
    fds[i] = open("/bin/securitytest", O_RDONLY, 0);
    if (fds[i] < 0) {
      saw_emfile = 1;
      break;
    }
    ok_count++;
  }

  for (i = 0; i < 8; i++) {
    if (fds[i] >= 0)
      close(fds[i]);
  }

  if (!saw_emfile)
    fail("NOFILE not enforced");
  if (ok_count < 1)
    fail("open failed before limit");
  puts("security: nofile ok");
}

static void check_setuid_drop(void) {
  struct atto_cap_set caps;

  if (setuid(1000) != 0)
    fail("setuid(1000)");
  if (getuid() != 1000)
    fail("uid not dropped");
  if (atto_capget(&caps) != 0)
    fail("capget after drop");
  if ((caps.effective & ATTO_CAP_BIT(ATTO_CAP_SETUID)) != 0)
    fail("CAP_SETUID still effective after drop");
  if ((caps.permitted & ATTO_CAP_BIT(ATTO_CAP_SETUID)) != 0)
    fail("CAP_SETUID still permitted after drop");
  if (caps.effective != 0 || caps.permitted != 0)
    fail("caps not cleared after drop");
  puts("security: drop ok");
}

static void check_setuid_fails(void) {
  if (setuid(0) == 0)
    fail("setuid(0) succeeded after drop");
  puts("security: setuid denied ok");
}

static void check_rlimit_raise_fails(void) {
  struct rlimit lim;
  struct rlimit raised;
  int r;

  if (getrlimit(RLIMIT_NOFILE, &lim) != 0)
    fail("getrlimit after drop");
  raised.rlim_cur = lim.rlim_cur;
  raised.rlim_max = lim.rlim_max + 1;
  r = setrlimit(RLIMIT_NOFILE, &raised);
  if (r == 0)
    fail("raised hard NOFILE without cap");
  puts("security: rlimit raise denied ok");
}

int main(void) {
  puts("security: start");
  check_caps_root();
  check_rlimits_lowering();
  check_nofile_enforced();
  check_setuid_drop();
  check_setuid_fails();
  check_rlimit_raise_fails();
  puts("security: ok");
  return 0;
}
