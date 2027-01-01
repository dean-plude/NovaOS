/*
 * bthaudio.c — a Bluetooth headset's links, for the program that plays on it
 *
 * While a paired headset's Hands-Free (0x111E) or Audio Sink (0x110B)
 * service is switched on (bthprops.cpl's BluetoothSetServiceState, which
 * reaches bthport.c), the mixer, audiodg.exe, finds it here (novasound.h's
 * SOUND_HEADSETS) and asks for the links its profiles are made of: L2CAP
 * channels and a voice link.  What the headset sends waits in a queue until
 * the mixer takes it; what it means is the mixer's business
 * (userland/programs/audiodg/headset.c).
 */
#include "ntapi.h"
#include "bthport.h"
#include "../drivers/audio.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../ke/waitq.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../um/um.h"

#define QUEUE  (32 * 1024)             /* what the headset sent and nobody took yet (the voice link's: 2 s) */

typedef struct { BthAudio *a; UINT8 link; } Link;
typedef struct { UINT16 link, len; } Packet;

struct BthAudio {
    BthAudio    *next;
    BthRadio    *r;
    BthDev      *d;
    NovaHeadset  about;
    volatile bool stop;
    bool         busy;                 /* a call about it is on its way: one at a time (g_lock) */
    Link         link[HEADSET_LINKS];
    BthChan     *chan[HEADSET_VOICE];
    KSpinLock    lock;                 /* the queue */
    WaitQueue    waitq;
    UINT32       head, tail;
    UINT8        q[QUEUE];
};

static KSpinLock g_lock = KSPINLOCK_INIT;      /* the list */
static BthAudio *g_list;
static UINT32    g_ids;
static volatile UINT32 g_changes;
static WaitQueue g_changed = WAITQ_INIT;

static void changed(void)
{
    __atomic_add_fetch(&g_changes, 1, __ATOMIC_ACQ_REL);
    waitq_wake(&g_changed);
}

/* From the headset, on the transport's thread: nothing here waits, and what
 * does not fit is lost */
static void rx(void *ctx, const UINT8 *p, UINT32 n)
{
    Link *l = ctx;
    BthAudio *a = l->a;
    Packet k = { l->link, (UINT16)n };
    if (n > NOVASOUND_PACKET) return;
    IrqState s = spin_lock_irqsave(&a->lock);
    if (QUEUE - (a->head - a->tail) >= sizeof(k) + n) {
        for (UINT32 i = 0; i < sizeof(k); i++) a->q[a->head++ % QUEUE] = ((const UINT8 *)&k)[i];
        for (UINT32 i = 0; i < n; i++) a->q[a->head++ % QUEUE] = p[i];
    }
    spin_unlock_irqrestore(&a->lock, s);
    waitq_wake(&a->waitq);
}

/* The next packet, into @out: false if there is none */
static bool take(BthAudio *a, Packet *k, UINT8 *out)
{
    IrqState s = spin_lock_irqsave(&a->lock);
    bool some = a->head != a->tail;
    if (some) {
        for (UINT32 i = 0; i < sizeof(*k); i++) ((UINT8 *)k)[i] = a->q[a->tail++ % QUEUE];
        for (UINT32 i = 0; i < k->len; i++) out[i] = a->q[a->tail++ % QUEUE];
    }
    spin_unlock_irqrestore(&a->lock, s);
    return some;
}

static void close_link(BthAudio *a, UINT32 link)
{
    if (link == HEADSET_VOICE) { if (BthScoIsOpen(a->d)) BthScoClose(a->r, a->d); return; }
    BthChan *c = a->chan[link];
    a->chan[link] = NULL;
    BthChanClose(a->r, c);
}

static UINT32 state(BthAudio *a)
{
    UINT32 s = BthDevUp(a->r, a->d) ? HEADSET_UP : 0;
    for (int i = 0; i < HEADSET_VOICE; i++) if (BthChanIsOpen(a->chan[i])) s |= 1u << i;
    return BthScoIsOpen(a->d) ? s | 1u << HEADSET_VOICE : s;
}

/* SOUND_HEADSETS: waits, at most a second, until they are others than at @seen */
void BthAudioList(UINT32 seen, NovaHeadsets *out)
{
    UINT32 gen = waitq_gen(&g_changed);
    if (g_changes == seen) waitq_wait(&g_changed, gen, 100);
    memset(out, 0, sizeof(*out));
    IrqState s = spin_lock_irqsave(&g_lock);
    out->changes = g_changes;
    for (BthAudio *a = g_list; a && out->count < NOVASOUND_HEADSETS; a = a->next)
        if (!a->stop) out->set[out->count++] = a->about;
    spin_unlock_irqrestore(&g_lock, s);
}

static BthAudio *enter(UINT32 id)
{
    IrqState s = spin_lock_irqsave(&g_lock);
    BthAudio *a = g_list;
    while (a && a->about.id != id) a = a->next;
    if (a && (a->stop || a->busy)) a = NULL;
    if (a) a->busy = true;
    spin_unlock_irqrestore(&g_lock, s);
    return a;
}

/* SOUND_HEADSET: @q, with the bytes sent or taken in @data
 * (NOVASOUND_PACKET of them).  False: it is gone, or this failed */
bool BthAudioCall(NovaHeadsetAsk *q, UINT8 *data)
{
    if (q->link >= HEADSET_LINKS || q->size > NOVASOUND_PACKET) return false;
    BthAudio *a = enter(q->id);
    if (!a) return false;
    bool ok = true;
    Packet k;
    switch (q->op) {
    case HEADSET_CONNECT:                                       /* (and what a mixer before this one left is let go) */
        for (UINT32 i = HEADSET_LINKS; i--;) close_link(a, i);
        while (take(a, &k, data)) {}
        ok = NT_SUCCESS(BthDevLink(a->r, a->d));
        break;
    case HEADSET_OPEN:
        close_link(a, q->link);
        if (q->link == HEADSET_VOICE) ok = NT_SUCCESS(BthScoOpen(a->r, a->d, rx, &a->link[q->link]));
        else {
            BthChan *c = BthChanOpen(a->r, a->d, (UINT16)q->value, rx, &a->link[q->link]);
            a->chan[q->link] = c;
            ok = c != NULL;
            q->size = c ? BthChanMtu(c) : 0;
        }
        break;
    case HEADSET_CLOSE:
        close_link(a, q->link);
        break;
    case HEADSET_SEND:
        ok = NT_SUCCESS(q->link == HEADSET_VOICE ? BthScoSend(a->r, a->d, data, q->size) : BthChanSend(a->r, a->chan[q->link], data, q->size));
        break;
    case HEADSET_RECEIVE: {
        UINT32 gen = waitq_gen(&a->waitq);
        bool got = take(a, &k, data);
        if (!got && q->value && !a->stop) {
            waitq_wait(&a->waitq, gen, q->value < 1000 ? (q->value + 9) / 10 : 100);
            got = take(a, &k, data);
        }
        q->link = got ? k.link : HEADSET_LINKS;
        q->size = got ? k.len : 0;
        break;
    }
    default:
        ok = false;
    }
    q->open = state(a);
    if (a->stop) ok = false;
    IrqState s = spin_lock_irqsave(&g_lock);
    a->busy = false;
    spin_unlock_irqrestore(&g_lock, s);
    return ok;
}

BthAudio *BthAudioStart(BthRadio *r, BthDev *d, const char *name, const UINT8 addr[6], UINT8 channel, bool a2dp)
{
    BthAudio *a = kzalloc(sizeof(*a));
    if (!a) return NULL;
    a->r = r;
    a->d = d;
    a->lock = (KSpinLock)KSPINLOCK_INIT;
    a->waitq = (WaitQueue)WAITQ_INIT;
    for (UINT8 i = 0; i < HEADSET_LINKS; i++) a->link[i] = (Link){ a, i };
    a->about.channel = channel;
    a->about.stereo = a2dp;
    strncpy(a->about.name, name, sizeof(a->about.name) - 1);
    for (int i = 0; i < 6; i++) a->about.addr[i] = addr[i];
    IrqState s = spin_lock_irqsave(&g_lock);
    a->about.id = ++g_ids;
    a->next = g_list;
    g_list = a;
    spin_unlock_irqrestore(&g_lock, s);
    changed();
    return a;
}

void BthAudioKick(BthAudio *a)
{
    if (!a) return;
    a->about.kicks++;
    changed();
}

void BthAudioStop(BthAudio *a)
{
    if (!a) return;
    a->stop = true;                                             /* (from here on nobody comes in) */
    changed();
    for (bool in = true; in;) {
        waitq_wake(&a->waitq);
        IrqState s = spin_lock_irqsave(&g_lock);
        in = a->busy;
        for (BthAudio **p = &g_list; !in && *p; p = &(*p)->next) if (*p == a) { *p = a->next; break; }
        spin_unlock_irqrestore(&g_lock, s);
        if (in) sched_sleep_tick();
    }
    for (UINT32 i = HEADSET_LINKS; i--;) close_link(a, i);
    kfree(a);
}
