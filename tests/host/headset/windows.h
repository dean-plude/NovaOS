/* What audiodg.exe's headset.c uses of Windows, on Linux's threads, for
 * tests/tools/test_headset.py */
#pragma once
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
typedef uint8_t UINT8; typedef uint16_t UINT16; typedef uint32_t UINT32; typedef uint64_t UINT64;
typedef int8_t INT8; typedef int16_t INT16; typedef int32_t INT32; typedef int64_t INT64;
typedef uint32_t DWORD; typedef int32_t LONG; typedef intptr_t LONG_PTR, INT_PTR; typedef uintptr_t ULONG_PTR;
typedef unsigned long long ULONGLONG;
typedef void *HANDLE, *LPVOID;
typedef union { long long QuadPart; } LARGE_INTEGER;
typedef pthread_rwlock_t SRWLOCK;
#define WINAPI
#define INFINITE 0xFFFFFFFFu
#define SRWLOCK_INIT PTHREAD_RWLOCK_INITIALIZER
#define min(a, b) ((a) < (b) ? (a) : (b))
#define InitializeSRWLock(l)          pthread_rwlock_init(l, NULL)
#define AcquireSRWLockExclusive(l)    pthread_rwlock_wrlock(l)
#define ReleaseSRWLockExclusive(l)    pthread_rwlock_unlock(l)
#define AcquireSRWLockShared(l)       pthread_rwlock_rdlock(l)
#define ReleaseSRWLockShared(l)       pthread_rwlock_unlock(l)
#define InterlockedExchange(p, v)     __atomic_exchange_n(p, (LONG)(v), __ATOMIC_SEQ_CST)
#define GetCurrentThread()            NULL
#define SetThreadPriority(t, p)       ((void)0)
#define CloseHandle(h)                free(h)
#define Sleep(ms)                     usleep((ms) * 1000u)
static inline int QueryPerformanceFrequency(LARGE_INTEGER *f) { f->QuadPart = 1000000000; return 1; }
static inline int QueryPerformanceCounter(LARGE_INTEGER *c)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    c->QuadPart = t.tv_sec * 1000000000LL + t.tv_nsec;
    return 1;
}
typedef DWORD (*ThreadStart)(void *);
typedef struct { ThreadStart f; void *arg; } Start;
static void *thread_start(void *p) { Start s = *(Start *)p; free(p); s.f(s.arg); return NULL; }
static inline HANDLE CreateThread(void *sa, size_t stack, ThreadStart f, void *arg, DWORD flags, DWORD *id)
{
    (void)sa; (void)stack; (void)flags; (void)id;
    pthread_t *t = malloc(sizeof(*t));
    Start *s = malloc(sizeof(*s));
    *s = (Start){ f, arg };
    pthread_create(t, NULL, thread_start, s);
    return t;
}
static inline void WaitForSingleObject(HANDLE t, DWORD ms) { (void)ms; pthread_join(*(pthread_t *)t, NULL); }
LONG_PTR NtNovaAudioCtl(INT_PTR h, unsigned op, unsigned long long arg, void *p);
