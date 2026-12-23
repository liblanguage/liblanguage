/* The part of C11 <threads.h> that the library uses. MinGW does not have it.
 * <windows.h> is not included here because it defines far, near and small. */
#ifndef LL_WIN32_THREADS_H
#define LL_WIN32_THREADS_H

typedef struct {
    void *state; /* INIT_ONCE */
} once_flag;
#define ONCE_FLAG_INIT {0}

typedef unsigned long tss_t;
typedef void (*tss_dtor_t)(void *);

enum { thrd_success = 0, thrd_error = 1 };

void ll_win32_call_once(once_flag *flag, void (*func)(void));
int ll_win32_tss_create(tss_t *key, tss_dtor_t destructor);
int ll_win32_tss_set(tss_t key, void *value);

#define call_once ll_win32_call_once
#define tss_create ll_win32_tss_create
#define tss_set ll_win32_tss_set

#endif
