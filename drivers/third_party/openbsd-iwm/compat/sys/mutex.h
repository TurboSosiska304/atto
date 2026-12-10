#pragma once
#include "../iwm_atto_compat.h"
#define rwlock mutex
#define rw_init(rw, name) mutex_init((iwm_mutex_t *)(rw), 0)
#define rw_enter_write(rw) mutex_enter((iwm_mutex_t *)(rw))
#define rw_exit_write(rw) mutex_exit((iwm_mutex_t *)(rw))
#define rw_enter_read(rw) mutex_enter((iwm_mutex_t *)(rw))
#define rw_exit_read(rw) mutex_exit((iwm_mutex_t *)(rw))
