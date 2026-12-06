/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2

size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
char *strchr(const char *s, int c);

long write(int fd, const void *buf, size_t count);
long read(int fd, void *buf, size_t count);
void exit(int status) __attribute__((noreturn));
long execve(const char *path, char *const argv[], char *const envp[]);
int open(const char *path, int flags);
int close(int fd);
int fork(void);
int wait(int *status);
int getpid(void);
int getuid(void);
int setuid(unsigned int uid);

int puts(const char *s);
int putchar(int c);
