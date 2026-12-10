#pragma once
#ifndef _IWM_REFCNT_DEFINED
#define _IWM_REFCNT_DEFINED
struct refcnt { unsigned int refs; unsigned int r_refs; };
#define refcnt_init(r) do { (r)->refs = 1; (r)->r_refs=1; } while (0)
#define refcnt_take(r) do { (r)->refs++; (r)->r_refs++; } while (0)
#define refcnt_rele(r) (--(r)->refs == 0)
#define refcnt_rele_wake(r) (--(r)->refs == 0)
#define refcnt_finalize(r,msg) do{ (void)(r); (void)(msg); }while(0)
#endif
