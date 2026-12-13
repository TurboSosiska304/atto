/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * Minimal TAILQ subset for the FreeBSD fsck_msdosfs port.
 * This is not a full sys/queue.h replacement.
 */

#pragma once

#define TAILQ_HEAD(name, type)                                                 \
  struct name {                                                                \
    struct type *tqh_first;                                                    \
    struct type **tqh_last;                                                    \
  }

#define TAILQ_ENTRY(type)                                                      \
  struct {                                                                     \
    struct type *tqe_next;                                                     \
    struct type **tqe_prev;                                                    \
  }

#define TAILQ_FIRST(head) ((head)->tqh_first)

#define TAILQ_INIT(head)                                                       \
  do {                                                                         \
    (head)->tqh_first = 0;                                                     \
    (head)->tqh_last = &(head)->tqh_first;                                     \
  } while (0)

#define TAILQ_INSERT_TAIL(head, elm, field)                                    \
  do {                                                                         \
    (elm)->field.tqe_next = 0;                                                 \
    (elm)->field.tqe_prev = (head)->tqh_last;                                  \
    *(head)->tqh_last = (elm);                                                 \
    (head)->tqh_last = &(elm)->field.tqe_next;                                 \
  } while (0)

#define TAILQ_INSERT_HEAD(head, elm, field)                                    \
  do {                                                                         \
    (elm)->field.tqe_next = (head)->tqh_first;                                 \
    if ((head)->tqh_first != 0)                                                \
      (head)->tqh_first->field.tqe_prev = &(elm)->field.tqe_next;              \
    else                                                                       \
      (head)->tqh_last = &(elm)->field.tqe_next;                               \
    (head)->tqh_first = (elm);                                                 \
    (elm)->field.tqe_prev = &(head)->tqh_first;                                \
  } while (0)

#define TAILQ_REMOVE(head, elm, field)                                         \
  do {                                                                         \
    if ((elm)->field.tqe_next != 0)                                            \
      (elm)->field.tqe_next->field.tqe_prev = (elm)->field.tqe_prev;           \
    else                                                                       \
      (head)->tqh_last = (elm)->field.tqe_prev;                                \
    *(elm)->field.tqe_prev = (elm)->field.tqe_next;                            \
  } while (0)

#define TAILQ_FOREACH(var, head, field)                                        \
  for ((var) = (head)->tqh_first; (var) != 0; (var) = (var)->field.tqe_next)
