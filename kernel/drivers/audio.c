/*
 * audio.c — the sound devices' rings
 *
 * Devices are attached by their drivers: the HD Audio card at boot, a
 * laptop's microphone array once the audio DSP's firmware runs (sof.c), a
 * USB or Bluetooth device when it is there.  What they play and what
 * becomes of what they record is the business of audiodg.exe, the mixer
 * (novasound.h), whose calls end here: on each tick (10 ms) it learns
 * where every output is and puts sound into the rings ahead of them, and
 * reads what the inputs recorded.
 *
 * Behind what it put there the rest of each output's ring is kept silent,
 * so that a mixer held up for longer than its lead (a busy machine) leaves
 * a gap rather than replaying the ring's last lap.  Should the mixer end,
 * the rings are silenced and the inputs stop until it is back.
 */

#include "audio.h"
#include "hda.h"
#include "sof.h"
#include "../lib/string.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../ke/spinlock.h"
#include "../ke/waitq.h"

#define FRAME 4                                       /* bytes of an output's: s16 x 2 */

typedef struct {
    const AudioOutput *o;                             /* one of the two */
    const AudioInput  *i;
    UINT32 id;
    UINT32 last_pos;                                  /* an output: where it was (bytes) */
    UINT64 base;                                      /* the frames of the laps before this one */
    UINT64 clear;                                     /* filled or silenced up to here (frames) */
    UINT32 cpos;                                      /* an input: read up to here (bytes) */
    bool   run;
} Dev;

static struct {
    KSpinLock lock;
    Dev       d[NOVASOUND_EACH * 2];                  /* attached, oldest first */
    int       n;
    UINT32    next_id, ticks;
    bool      open;                                   /* the mixer has them */
    UINT32    louder, quieter, mute;                  /* the volume keys, since the last tick */
} g = { .lock = KSPINLOCK_INIT, .next_id = 1 };

static UINT32 channels(const Dev *t) { return t->i && t->i->channels ? t->i->channels : 2; }

/* Output @t's position as an absolute frame count (lock held) */
static UINT64 hw_abs(Dev *t)
{
    UINT32 pos = t->o->position(t->o->ctx);
    if (pos < t->last_pos) t->base += t->o->bytes / FRAME;
    t->last_pos = pos;
    return t->base + pos / FRAME;
}

/* Device @id of a direction (lock held); NULL if it is not there */
static Dev *find(bool input, UINT32 id)
{
    for (int k = 0; k < g.n; k++)
        if (g.d[k].id == id && (g.d[k].i != NULL) == input) return &g.d[k];
    return NULL;
}

static void run(Dev *t, bool on)
{
    if (t->run == on) return;
    t->run = on;
    if (t->i->run) t->i->run(t->i->ctx, on);
    if (on) t->cpos = t->i->position(t->i->ctx);      /* reads on from here */
}

/* -----------------------------------------------------------------------
 * The drivers' side
 * ----------------------------------------------------------------------- */
static bool attach(const AudioOutput *o, const AudioInput *i)
{
    int same = 0;
    IrqState st = spin_lock_irqsave(&g.lock);
    for (int k = 0; k < g.n; k++) same += (g.d[k].i != NULL) == (i != NULL);
    bool ok = same < NOVASOUND_EACH;
    if (ok) {
        Dev *t = &g.d[g.n++];
        *t = (Dev){ .o = o, .i = i, .id = g.next_id++ };
        if (o) {
            t->last_pos = o->position(o->ctx);
            t->clear = t->last_pos / FRAME;
        }
    }
    spin_unlock_irqrestore(&g.lock, st);
    if (!ok) kprintf("[AUDIO] %s not attached: %d %s already\n", o ? o->name : i->name, NOVASOUND_EACH, o ? "outputs" : "inputs");
    return ok;
}

static void detach(const AudioOutput *o, const AudioInput *i)
{
    IrqState st = spin_lock_irqsave(&g.lock);
    for (Dev *t = g.d; t < g.d + g.n; t++) {
        if (t->o != o || t->i != i) continue;         /* (gone: an input isn't stopped through it) */
        g.n--;
        memmove(t, t + 1, (size_t)(g.d + g.n - t) * sizeof(*t));
        break;
    }
    spin_unlock_irqrestore(&g.lock, st);
}

bool AudioOutputAttach(const AudioOutput *o) { return attach(o, NULL); }
void AudioOutputDetach(const AudioOutput *o) { detach(o, NULL); }
bool AudioInputAttach(const AudioInput *i)   { return attach(NULL, i); }
void AudioInputDetach(const AudioInput *i)   { detach(NULL, i); }

void AudioInputRestart(AudioInput *i, INT16 *ring, UINT32 bytes)
{
    IrqState st = spin_lock_irqsave(&g.lock);
    i->ring = ring;
    i->bytes = bytes;
    for (int k = 0; k < g.n; k++)
        if (g.d[k].i == i && g.d[k].run) g.d[k].cpos = i->position(i->ctx);
    spin_unlock_irqrestore(&g.lock, st);
}

static UINT32 hda_position(void *ctx) { (void)ctx; return HdaPosition(); }
static AudioOutput g_hda_out = { .key = "HDA", .position = hda_position };
static UINT32 hda_cposition(void *ctx) { (void)ctx; return HdaCapturePosition(); }
static void hda_crun(void *ctx, bool on) { (void)ctx; HdaCapture(on); }
static AudioInput g_hda_in = { .key = "HDA", .position = hda_cposition, .run = hda_crun };
static char g_hda_in_name[96];

bool AudioInit(void)
{
    if (!HdaInit()) return false;
    SofStart();                                     /* the laptop's digital microphones, behind the audio DSP */
    g_hda_out.name = HdaName();
    g_hda_out.ring = HdaRing(&g_hda_out.bytes);
    AudioOutputAttach(&g_hda_out);
    if (HdaCanRecord()) {
        ksnprintf(g_hda_in_name, sizeof(g_hda_in_name), "%s (%s)", HdaInputName(), HdaName());
        g_hda_in.name = g_hda_in_name;
        g_hda_in.ring = HdaCaptureRing(&g_hda_in.bytes);
        AudioInputAttach(&g_hda_in);
    }
    return true;
}

void AudioKey(int louder)
{
    IrqState st = spin_lock_irqsave(&g.lock);
    if (g.open) *(louder > 0 ? &g.louder : louder < 0 ? &g.quieter : &g.mute) += 1;
    spin_unlock_irqrestore(&g.lock, st);
}

/* -----------------------------------------------------------------------
 * The mixer's side
 * ----------------------------------------------------------------------- */
bool AudioMixerOpen(void)
{
    IrqState st = spin_lock_irqsave(&g.lock);
    bool ok = !g.open;
    g.open = true;
    spin_unlock_irqrestore(&g.lock, st);
    return ok;
}

void AudioMixerClose(void)
{
    IrqState st = spin_lock_irqsave(&g.lock);
    for (Dev *t = g.d; t < g.d + g.n; t++) {
        if (t->i) { run(t, false); continue; }
        memset(t->o->ring, 0, t->o->bytes);
        t->clear = hw_abs(t);
    }
    g.open = false;
    spin_unlock_irqrestore(&g.lock, st);
}

/* Silence output @t's ring from where it was filled up to on, as far as
 * the device is, which holds the last lap (lock held) */
static void silence(Dev *t, UINT64 hw)
{
    UINT32 frames = t->o->bytes / FRAME;
    if (t->clear < hw) t->clear = hw;
    while (t->clear < hw + frames) {
        UINT32 off = (UINT32)(t->clear % frames);
        UINT64 n = hw + frames - t->clear;
        if (n > frames - off) n = frames - off;
        memset(t->o->ring + (size_t)off * 2, 0, (size_t)n * FRAME);
        t->clear += n;
    }
}

/* The mixer's tick.  audiodg.exe's thread may be on any CPU, and asleep
 * there until the next tick it would keep that CPU's tick going for good
 * (sched_idle_stop_tick; idletest's "CPU 1 stopped its tick while
 * idle").  So the tick is waited for here on CPU 0, whose tick runs
 * anyway, by a pinned thread, as the mixer did when it was in the kernel,
 * and the mixer sleeps in a wait queue with no deadline of the tick's. */
static WaitQueue g_tick = WAITQ_INIT;

static void ticker(void *arg)
{
    (void)arg;
    for (;;) {
        sched_sleep_tick();
        waitq_wake(&g_tick);
    }
}

static void wait_tick(void)
{
    static int ticker_state;                    /* 0 not started, 1 running, 2 could not start */
    if (__atomic_exchange_n(&ticker_state, 1, __ATOMIC_ACQ_REL) == 0 &&   /* (one mixer: only it calls) */
        !sched_create_pinned_thread("mixer tick", ticker, NULL, PRIO_DEVICE, THREAD_STACK_SIZE))
        __atomic_store_n(&ticker_state, 2, __ATOMIC_RELEASE);
    if (__atomic_load_n(&ticker_state, __ATOMIC_ACQUIRE) == 2) { sched_sleep_tick(); return; }
    waitq_wait(&g_tick, waitq_gen(&g_tick), 100);   /* (a second at most, should the ticker be held up) */
}

void AudioMixerTick(NovaSoundState *out)
{
    wait_tick();
    if (g.ticks++ % 50 == 0) HdaPollJacks();          /* headphones in or out (twice a second) */
    memset(out, 0, sizeof(*out));
    IrqState st = spin_lock_irqsave(&g.lock);
    out->louder = g.louder;
    out->quieter = g.quieter;
    out->mute = g.mute;
    g.louder = g.quieter = g.mute = 0;
    for (Dev *t = g.d; t < g.d + g.n; t++) {
        UINT32 rate = t->o ? t->o->rate : t->i->rate;
        NovaSoundCard *c = &out->card[out->count++];
        *c = (NovaSoundCard){ .id = t->id, .input = t->i != NULL, .rate = rate ? rate : AUDIO_RATE, .channels = channels(t) };
        if (t->o) silence(t, c->at = hw_abs(t));
    }
    spin_unlock_irqrestore(&g.lock, st);
}

bool AudioMixerName(UINT32 id, NovaSoundName *out)
{
    memset(out, 0, sizeof(*out));
    IrqState st = spin_lock_irqsave(&g.lock);
    Dev *t = find(false, id);
    if (!t) t = find(true, id);
    if (t) {
        const char *name = t->o ? t->o->name : t->i->name, *key = t->o ? t->o->key : t->i->key;
        strncpy(out->name, name, sizeof(out->name) - 1);
        strncpy(out->key, key ? key : name, sizeof(out->key) - 1);
    }
    spin_unlock_irqrestore(&g.lock, st);
    return t != NULL;
}

bool AudioMixerPlay(UINT32 id, UINT64 at, const INT16 *frames, UINT32 n)
{
    IrqState st = spin_lock_irqsave(&g.lock);
    Dev *t = find(false, id);
    if (t) {
        UINT32 size = t->o->bytes / FRAME;
        UINT64 hw = hw_abs(t), end = at + n;
        bool fits = at < end && end <= hw + size;
        for (UINT64 f = at < hw ? hw : at; fits && f < end;) {       /* (what the device has passed is left out) */
            UINT32 off = (UINT32)(f % size);
            UINT64 m = end - f;
            if (m > size - off) m = size - off;
            memcpy(t->o->ring + (size_t)off * 2, frames + (size_t)(f - at) * 2, (size_t)m * FRAME);
            f += m;
        }
        if (fits && t->clear < end) t->clear = end;
    }
    spin_unlock_irqrestore(&g.lock, st);
    return t != NULL;
}

bool AudioMixerRecord(UINT32 id, bool on)
{
    IrqState st = spin_lock_irqsave(&g.lock);
    Dev *t = find(true, id);
    if (t) run(t, on);
    spin_unlock_irqrestore(&g.lock, st);
    return t != NULL;
}

UINT32 AudioMixerRecorded(UINT32 id, void *out, UINT32 bytes, UINT32 most, UINT32 *frame)
{
    UINT32 n = 0;
    IrqState st = spin_lock_irqsave(&g.lock);
    Dev *t = find(true, id);
    if (t && t->run) {
        UINT32 fb = *frame = channels(t) * 2, pos = t->i->position(t->i->ctx);
        if (most > bytes / fb) most = bytes / fb;
        while (t->cpos != pos && n < most) {
            UINT32 m = ((pos > t->cpos ? pos : t->i->bytes) - t->cpos) / fb;     /* up to the wrap first */
            if (m > most - n) m = most - n;
            memcpy((UINT8 *)out + (size_t)n * fb, (const UINT8 *)t->i->ring + t->cpos, (size_t)m * fb);
            n += m;
            t->cpos += m * fb;
            if (!m || t->cpos >= t->i->bytes) t->cpos = 0;
        }
    }
    spin_unlock_irqrestore(&g.lock, st);
    return n;
}
