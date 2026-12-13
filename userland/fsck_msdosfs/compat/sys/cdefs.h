/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <sys/types.h>

#ifndef __dead2
#define __dead2 __attribute__((__noreturn__))
#endif

#ifndef __printflike
#define __printflike(fmt, arg) __attribute__((__format__(__printf__, fmt, arg)))
#endif

#ifndef __RCSID
#define __RCSID(x)
#endif

#ifndef __unused
#define __unused __attribute__((__unused__))
#endif

/*
 * BSD type aliases used by the upstream FreeBSD fsck_msdosfs sources.
 * musl provides some of these but not all.
 */
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
#ifndef uint
typedef unsigned int uint;
#endif

/*
 * atto's read/write syscalls currently cap each call at 4096 bytes.
 * fsck_msdosfs reads/writes larger buffers, so loop to completion.
 */
#include <unistd.h>
ssize_t atto_read_full(int fd, void *buf, size_t count);
ssize_t atto_write_full(int fd, const void *buf, size_t count);
#define read(fd, buf, count) atto_read_full((fd), (buf), (count))
#define write(fd, buf, count) atto_write_full((fd), (buf), (count))
