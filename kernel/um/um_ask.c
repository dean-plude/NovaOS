/*
 * um_ask.c — asking a program that works for the kernel (um_ask.h)
 */

#include "um_ask.h"
#include "um_internal.h"
#include "../ke/printf.h"
#include "../ke/probe.h"
#include "../ke/scheduler.h"
#include "../lib/string.h"

#define ANSWER_TICKS (20 * 100)

enum { FREE, ASKED, TAKEN, ANSWERED, LOST };
typedef struct { UINT32 op, seq; } Head;

static void wipe(void *p, UINT32 n)
{
    volatile UINT8 *b = p;
    while (n--) *b++ = 0;
}

/* From state @from to @to, copying the question to @out, or from @in, and
 * forgetting it when it is answered or lost */
static bool step(UmDoor *d, int from, int to, void *out, const void *in)
{
    IrqState s = spin_lock_irqsave(&d->lock);
    bool ok = d->state == from;
    if (ok) {
        if (out) memcpy(out, d->q, d->size);
        if (in) memcpy(d->q, in, d->size);
        if (to == FREE) wipe(d->q, d->size);
        d->state = to;
    }
    spin_unlock_irqrestore(&d->lock, s);
    if (ok) waitq_wake(&d->waitq);
    return ok;
}

bool um_ask(UmDoor *d, void *q)
{
    UINT64 end = sched_ticks() + ANSWER_TICKS;
    Head *h = q;
    h->seq = __atomic_add_fetch(&d->seq, 1, __ATOMIC_RELAXED);
    UINT32 seq = h->seq;
    for (bool asked = false; sched_ticks() < end;) {
        UINT32 gen = waitq_gen(&d->waitq);
        if (!asked) asked = step(d, FREE, ASKED, NULL, q);       /* (someone else's question first) */
        else if (step(d, ANSWERED, FREE, q, NULL)) return true;
        else if (d->state == LOST) break;
        waitq_wait(&d->waitq, gen, 10);
    }
    IrqState s = spin_lock_irqsave(&d->lock);
    if (((Head *)d->q)->seq == seq) { wipe(d->q, d->size); d->state = FREE; }
    spin_unlock_irqrestore(&d->lock, s);
    waitq_wake(&d->waitq);
    kprintf("%s did not answer\n", d->who);
    return false;
}

UINT64 um_answer(UmDoor *d, UINT64 ptr)
{
    if (__atomic_exchange_n(&d->serving, 1, __ATOMIC_ACQUIRE)) return 0;      /* (the program has one thread for this) */
    UINT64 r = 0;
    if (NT_SUCCESS(CopyFromUser(d->mine, (const void *)(uintptr_t)ptr, d->size))) {
        Head *h = d->mine;
        if (!h->op) step(d, TAKEN, LOST, NULL, NULL);            /* (the one before it ended with a question) */
        else if (h->seq == ((Head *)d->q)->seq) step(d, TAKEN, ANSWERED, NULL, d->mine);
        while (!um_stopping()) {
            UINT32 gen = waitq_gen(&d->waitq);
            if (step(d, ASKED, TAKEN, d->mine, NULL)) {
                r = NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, d->mine, d->size)) ? 1 : 0;
                break;
            }
            waitq_wait(&d->waitq, gen, 100);
        }
    }
    wipe(d->mine, d->size);
    __atomic_store_n(&d->serving, 0, __ATOMIC_RELEASE);
    return r;
}
