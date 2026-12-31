/*
 * um_ask.h — the kernel asks a program that works for it, and sleeps until
 * the answer: one question at a time through each door
 *
 * The program waits in a system call for a question, and gives its answer
 * when it comes back for the next one.  Questions are structures that begin
 * with an operation (0: none) and a number that is the kernel's.
 */
#pragma once

#include "../include/types.h"
#include "../ke/spinlock.h"
#include "../ke/waitq.h"

typedef struct {
    const char     *who;                /* for the log: "[WLAN] The Wi-Fi service" */
    UINT32          size;               /* the question's */
    void           *q, *mine;           /* the question, and the program's copy of it */
    KSpinLock       lock;               /* state and *q */
    WaitQueue       waitq;
    volatile int    state;
    UINT32          seq;
    volatile int    serving;
} UmDoor;

#define UM_DOOR(name, type, who_)                                                        \
    static type name##_q, name##_mine;                                                   \
    static UmDoor name = { .who = who_, .size = sizeof(type), .q = &name##_q, .mine = &name##_mine, \
                           .lock = KSPINLOCK_INIT, .waitq = WAITQ_INIT }

/* Ask @q; its answer comes in @q.  Sleeps until then: false if the program
 * does not answer (it is not running; 20 seconds, as it may be starting) */
bool   um_ask(UmDoor *d, void *q);
/* The program's call: its answer to the last question from @ptr, and the
 * next there.  1, or 0 when it should end */
UINT64 um_answer(UmDoor *d, UINT64 ptr);
