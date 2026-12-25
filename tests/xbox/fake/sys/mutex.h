/* counts, so that a test can see whether the lock is held */
#pragma once
typedef int sys_mutex_t; typedef struct { int attr_recursive; } sys_mutex_attr_t;
#define SYS_MUTEX_ATTR_RECURSIVE 1
#define sysMutexAttrInitialize(a) ((a).attr_recursive = 0)
extern int t_locked;
static inline int sysMutexCreate(sys_mutex_t *m, sys_mutex_attr_t *a) { (void)a; *m = 1; return 0; }
static inline int sysMutexLock(sys_mutex_t m, int t) { (void)m; (void)t; t_locked++; return 0; }
static inline int sysMutexUnlock(sys_mutex_t m) { (void)m; t_locked--; return 0; }
static inline int sysMutexDestroy(sys_mutex_t m) { (void)m; return 0; }
