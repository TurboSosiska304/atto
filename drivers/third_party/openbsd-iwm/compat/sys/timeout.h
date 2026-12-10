#pragma once
#include <stdint.h>
struct timeout {
  void (*to_func)(void *);
  void *to_arg;
  int to_time;
  int to_flags;
};
#define timeout_set(t,f,a) do{ (t)->to_func=(f); (t)->to_arg=(a); (t)->to_time=0; (t)->to_flags=0; }while(0)
#define timeout_add_msec(t,ms) do{ (void)(t); (void)(ms); }while(0)
#define timeout_add_sec(t,s) do{ (void)(t); (void)(s); }while(0)
#define timeout_add(t,ticks_) do{ (void)(t); (void)(ticks_); }while(0)
#define timeout_del(t) (0)
#define timeout_pending(t) (0)
#define timeout_initialized(t) (1)
