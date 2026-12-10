#pragma once
struct task { void (*fn)(void *); void *arg; };
#define task_set(t, fn_, arg_) do{ (t)->fn=(fn_); (t)->arg=(arg_); }while(0)
#define task_add(s, t) do{ (void)(s); }while(0)
#define task_del(s, t) do{ (void)(s); (void)(t); }while(0)
typedef int taskq_t;
#define taskq_create(n,m,ipl,f) ((taskq_t*)0)
#define taskq_destroy(q) do{}while(0)
#define system_taskq ((taskq_t*)0)
