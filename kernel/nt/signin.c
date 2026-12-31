/*
 * signin.c — the kernel's end of the Wi-Fi sign-in (signin.h): a question
 * and its answer, one at a time
 */

#include "signin.h"
#include "../ke/printf.h"
#include "../ke/probe.h"
#include "../ke/scheduler.h"
#include "../ke/waitq.h"
#include "../lib/string.h"
#include "../um/um_internal.h"

#define ANSWER_TICKS (20 * 100)         /* the service has this long: it may be starting, or starting again */

static enum { FREE, ASKED, TAKEN, ANSWERED, LOST } g_state;
static KSpinLock  g_lock = KSPINLOCK_INIT;      /* g_state and g_q */
static WaitQueue  g_waitq = WAITQ_INIT;
static NovaSignin g_q;
static UINT32     g_seq;

/* From state @from to @to, copying the question out to or in from @q */
static bool step(int from, int to, NovaSignin *out, const NovaSignin *in)
{
    IrqState s = spin_lock_irqsave(&g_lock);
    bool ok = (int)g_state == from;
    if (ok) {
        if (out) *out = g_q;
        if (in) g_q = *in;
        g_state = to;
    }
    spin_unlock_irqrestore(&g_lock, s);
    if (ok) waitq_wake(&g_waitq);
    return ok;
}

bool SigninAsk(NovaSignin *q)
{
    static const NovaSignin none;
    UINT64 end = sched_ticks() + ANSWER_TICKS;
    q->seq = __atomic_add_fetch(&g_seq, 1, __ATOMIC_RELAXED);
    for (bool asked = false; sched_ticks() < end;) {
        UINT32 gen = waitq_gen(&g_waitq);
        if (!asked) asked = step(FREE, ASKED, NULL, q);          /* (another adapter's question first) */
        else if (step(ANSWERED, FREE, q, &none)) return true;
        else if (g_state == LOST) break;
        waitq_wait(&g_waitq, gen, 10);
    }
    IrqState s = spin_lock_irqsave(&g_lock);
    if (g_q.seq == q->seq) { g_q = none; g_state = FREE; }
    spin_unlock_irqrestore(&g_lock, s);
    waitq_wake(&g_waitq);
    kprintf("[WLAN] The Wi-Fi service did not answer\n");
    return false;
}

UINT64 SigninServe(UINT64 ptr)
{
    static NovaSignin q;                /* (the service has one thread for this) */
    static volatile int serving;
    if (!um_caller_is_admin() || __atomic_exchange_n(&serving, 1, __ATOMIC_ACQUIRE)) return 0;
    UINT64 r = 0;
    if (NT_SUCCESS(CopyFromUser(&q, (const void *)(uintptr_t)ptr, sizeof(q)))) {
        if (q.op == SIGNIN_NONE) step(TAKEN, LOST, NULL, NULL);  /* (the service before it ended with a question) */
        else if (q.seq == g_q.seq) step(TAKEN, ANSWERED, NULL, &q);
        while (!um_stopping()) {
            UINT32 gen = waitq_gen(&g_waitq);
            if (step(ASKED, TAKEN, &q, NULL)) {
                r = NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, &q, sizeof(q))) ? 1 : 0;
                break;
            }
            waitq_wait(&g_waitq, gen, 100);
        }
    }
    memset(&q, 0, sizeof(q));
    __atomic_store_n(&serving, 0, __ATOMIC_RELEASE);
    return r;
}
