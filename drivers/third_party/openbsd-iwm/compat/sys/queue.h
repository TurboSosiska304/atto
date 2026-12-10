#pragma once
/* minimal queue macros stub */
#ifndef STAILQ_ENTRY
#define STAILQ_ENTRY(type) struct { struct type *stqe_next; }
#define STAILQ_HEAD(name, type) struct name { struct type *stqh_first; struct type **stqh_last; }
#define STAILQ_INIT(head) do { (head)->stqh_first = 0; (head)->stqh_last = &(head)->stqh_first; } while(0)
#endif
