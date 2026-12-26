/**
 * @file sync_compat.h
 * @brief POSIX pthread/semaphore API'sinin Linux ve Windows (MinGW) uyumluluk katmanı.
 *
 * Linux/POSIX sistemlerde doğrudan standart <pthread.h> ve <semaphore.h>
 * başlıklarını kullanır. Windows (MinGW) üzerinde geliştirme ve birim test
 * yapılabilmesi için aynı POSIX fonksiyon imzalarını Win32 API'sine eşler.
 */

#ifndef SYNC_COMPAT_H
#define SYNC_COMPAT_H

#ifndef _WIN32

#include <pthread.h>
#include <semaphore.h>
#include <errno.h>
#include <time.h>

/**
 * @brief Mutex'i en fazla timeout_ms kadar bekleyerek almayı dener.
 * @return 0 kilit alındıysa, sıfırdan farklı bir değer süre dolduysa.
 */
static inline int sync_mutex_timedlock(pthread_mutex_t *m, int timeout_ms) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_ms / 1000;
    ts.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000L;
    }
    return pthread_mutex_timedlock(m, &ts);
}

#else /* _WIN32 (MinGW uyumluluk katmanı) */

#include <windows.h>
#include <stdlib.h>
#include <errno.h>

/* ---- Mutex ---- */
typedef CRITICAL_SECTION pthread_mutex_t;

static inline int pthread_mutex_init(pthread_mutex_t *m, const void *attr) {
    (void)attr;
    InitializeCriticalSection(m);
    return 0;
}

static inline int pthread_mutex_destroy(pthread_mutex_t *m) {
    DeleteCriticalSection(m);
    return 0;
}

static inline int pthread_mutex_lock(pthread_mutex_t *m) {
    EnterCriticalSection(m);
    return 0;
}

static inline int pthread_mutex_unlock(pthread_mutex_t *m) {
    LeaveCriticalSection(m);
    return 0;
}

static inline int pthread_mutex_trylock(pthread_mutex_t *m) {
    return TryEnterCriticalSection(m) ? 0 : EBUSY;
}

/* CRITICAL_SECTION süreli bekleme sunmadığı için 1 ms aralıklarla denenir */
static inline int sync_mutex_timedlock(pthread_mutex_t *m, int timeout_ms) {
    for (int waited = 0; waited < timeout_ms; waited++) {
        if (TryEnterCriticalSection(m)) {
            return 0;
        }
        Sleep(1);
    }
    return TryEnterCriticalSection(m) ? 0 : EBUSY;
}

/* ---- Semafor ---- */
typedef HANDLE sem_t;

static inline int sem_init(sem_t *sem, int pshared, unsigned int value) {
    (void)pshared;
    *sem = CreateSemaphoreA(NULL, (LONG)value, 0x7FFFFFFF, NULL);
    return (*sem != NULL) ? 0 : -1;
}

static inline int sem_destroy(sem_t *sem) {
    return CloseHandle(*sem) ? 0 : -1;
}

static inline int sem_wait(sem_t *sem) {
    return (WaitForSingleObject(*sem, INFINITE) == WAIT_OBJECT_0) ? 0 : -1;
}

static inline int sem_trywait(sem_t *sem) {
    DWORD res = WaitForSingleObject(*sem, 0);
    if (res == WAIT_OBJECT_0) {
        return 0;
    }
    errno = EAGAIN;
    return -1;
}

static inline int sem_post(sem_t *sem) {
    return ReleaseSemaphore(*sem, 1, NULL) ? 0 : -1;
}

/* ---- İş Parçacığı (Thread) ---- */
typedef HANDLE pthread_t;

typedef struct {
    void *(*start_routine)(void *);
    void *arg;
} WinThreadStartArg;

static DWORD WINAPI win_thread_trampoline(LPVOID param) {
    WinThreadStartArg *s = (WinThreadStartArg *)param;
    void *(*fn)(void *) = s->start_routine;
    void *arg = s->arg;
    free(s);
    fn(arg);
    return 0;
}

static inline int pthread_create(pthread_t *thread, const void *attr,
                                 void *(*start_routine)(void *), void *arg) {
    (void)attr;
    WinThreadStartArg *s = (WinThreadStartArg *)malloc(sizeof(WinThreadStartArg));
    if (s == NULL) {
        return -1;
    }
    s->start_routine = start_routine;
    s->arg = arg;
    *thread = CreateThread(NULL, 0, win_thread_trampoline, s, 0, NULL);
    if (*thread == NULL) {
        free(s);
        return -1;
    }
    return 0;
}

static inline int pthread_join(pthread_t thread, void **retval) {
    (void)retval;
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    return 0;
}

#endif /* _WIN32 */

#endif /* SYNC_COMPAT_H */
