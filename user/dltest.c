/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <stddef.h>

void *dlopen(const char *path, int mode);
void *dlsym(void *handle, const char *name);
int dlclose(void *handle);
char *dlerror(void);

static long sys_write(int fd, const void *buf, unsigned long len) {
  long ret;

  asm volatile("syscall"
               : "=a"(ret)
               : "a"(1), "D"(fd), "S"(buf), "d"(len)
               : "rcx", "r11", "memory");
  return ret;
}

static void print(const char *s) {
  unsigned long n = 0;

  while (s[n] != '\0')
    n++;
  (void)sys_write(1, s, n);
}

__attribute__((noreturn)) void _start(void) {
  void *h;
  int (*add)(int, int);
  const char *(*name_fn)(void);
  void *bad;
  long ret;

  h = dlopen("/lib/libplugin.so", 0);
  if (h == NULL) {
    print("dlopen: fail\n");
    asm volatile("syscall"
                 : "=a"(ret)
                 : "a"(60), "D"(1)
                 : "rcx", "r11", "memory");
    __builtin_unreachable();
  }
  print("dlopen: ok\n");

  add = (int (*)(int, int))dlsym(h, "plugin_add");
  name_fn = (const char *(*)(void))dlsym(h, "plugin_name");
  if (add == NULL || name_fn == NULL) {
    print("dlsym: fail\n");
    asm volatile("syscall"
                 : "=a"(ret)
                 : "a"(60), "D"(1)
                 : "rcx", "r11", "memory");
    __builtin_unreachable();
  }
  print("dlsym: ok\n");

  if (add(2, 3) == 5 && name_fn()[0] == 'a') {
    print("dlcall: ok\n");
  } else {
    print("dlcall: fail\n");
  }

  bad = dlsym(h, "no_such_symbol");
  if (bad == NULL)
    print("dlbad: rejected\n");
  else
    print("dlbad: fail\n");

  if (dlclose(h) == 0)
    print("dlclose: ok\n");
  else
    print("dlclose: fail\n");

  asm volatile("syscall"
               : "=a"(ret)
               : "a"(60), "D"(0)
               : "rcx", "r11", "memory");
  __builtin_unreachable();
}
