/*
 * mix.c — the programs' streams, mixed (audiodg.h)
 *
 * On every tick (10 ms) and for every output the running streams that play
 * on it are mixed up to 80 ms ahead of where the device is, at the output's
 * own rate: a stream at that rate is copied, any other converted to it by
 * linear interpolation as it is mixed (so a sound reaches a device
 * converted once at most, and a 44.1 kHz sound on a 44.1 kHz USB headset
 * arrives sample for sample).
 *
 * Recording runs the other way: while a running stream records from an
 * input, that input is recording, and on every tick the new frames are
 * copied into each of those streams, converted from the input's rate to the
 * stream's where they differ (and to stereo from an input with another
 * channel count: a microphone array's 4).
 *
 * A stream uses the default device unless its program chose one, and goes
 * to the default when that one leaves.
 *
 * What a program writes into its stream's memory is taken for numbers and
 * sound, never for a size or a place: those are kept here.
 */
#include "audiodg.h"

#define STREAMS   128
#define CHUNK     (NOVASOUND_IO / 4)            /* frames mixed at once */
#define MIN_RATE  8000
#define MAX_RATE  384000

typedef struct {
    NovaSoundShare *m;                          /* NULL: free */
    HANDLE   program;
    unsigned room;
    bool     input;
    unsigned take, got, put;                    /* playing: taken up to @got; recording: filled up to @put */
    unsigned mixed_on;                          /* playing: the output its last frames went to */
    unsigned long long end;                     /* and where they end there */
    /* converting to (from) the device's rate: playing gives frames between
     * the frames @a and @b it took last, @phase / (device rate) of the way;
     * recording between the last frame recorded (@a) and the next */
    unsigned phase;
    int      a[2], b[2];
} Stream;

static Stream g_s[STREAMS];
static int    g_acc[CHUNK * 2];
static short  g_io[NOVASOUND_IO / 2];

static short *ring(const Stream *s, unsigned f) { return (short *)((char *)s->m + NOVASOUND_FRAMES) + (size_t)(f & (s->room - 1)) * 2; }
static unsigned rate_of(const Stream *s) { unsigned r = s->m->rate; return r < MIN_RATE ? MIN_RATE : r > MAX_RATE ? MAX_RATE : r; }
static unsigned volume(unsigned v) { return min(v, NOVASOUND_FULL); }

bool StreamAdd(NovaSoundShare *m, size_t bytes, HANDLE program)
{
    unsigned room = m->room;
    if (!room || room > NOVASOUND_ROOM_MAX || (room & (room - 1)) || bytes < NOVASOUND_FRAMES + (size_t)room * 4) return false;
    for (int i = 0; i < STREAMS; i++) {
        Stream *s = &g_s[i];
        if (s->m) continue;
        *s = (Stream){ .m = m, .program = program, .room = room, .input = m->input != 0, .take = m->at_take, .got = m->got, .put = m->put };
        return true;
    }
    return false;
}

static void leave(Stream *s)
{
    UnmapViewOfFile(s->m);
    CloseHandle(s->program);
    s->m = NULL;
}

/* -----------------------------------------------------------------------
 * Playing
 * ----------------------------------------------------------------------- */
/* Mix up to @n frames of @s at device rate @rate into g_acc; how many there were */
static unsigned mix_stream(Stream *s, unsigned rate, unsigned n)
{
    unsigned waits = __atomic_load_n(&s->m->put, __ATOMIC_ACQUIRE) - s->got, sr = rate_of(s), m = 0;
    int vl = (int)volume(s->m->left), vr = (int)volume(s->m->right);
    if (waits > s->room) waits = 0;                             /* (nonsense) */
    if (sr == rate) {                                           /* the device's rate: copied */
        m = min(waits, n);
        for (unsigned f = 0; f < m; f++) {
            const short *src = ring(s, s->got + f);
            g_acc[f * 2]     += (int)((long long)src[0] * vl >> 16);
            g_acc[f * 2 + 1] += (int)((long long)src[1] * vr >> 16);
        }
        s->got += m;
        if (m) {                                                /* (where conversion would go on from) */
            const short *last = ring(s, s->got - 1);
            s->a[0] = s->b[0] = last[0];
            s->a[1] = s->b[1] = last[1];
            s->phase = rate;
        }
    } else {                                                    /* converted: each output frame between the last two taken */
        for (; m < n; m++) {
            while (s->phase >= rate) {
                if (!waits) goto out;
                const short *src = ring(s, s->got);
                s->a[0] = s->b[0];
                s->a[1] = s->b[1];
                s->b[0] = src[0];
                s->b[1] = src[1];
                s->got++;
                waits--;
                s->phase -= rate;
            }
            int l = s->a[0] + (int)((long long)(s->b[0] - s->a[0]) * s->phase / rate);
            int r = s->a[1] + (int)((long long)(s->b[1] - s->a[1]) * s->phase / rate);
            g_acc[m * 2]     += (int)((long long)l * vl >> 16);
            g_acc[m * 2 + 1] += (int)((long long)r * vr >> 16);
            s->phase += sr;
        }
    }
out:
    __atomic_store_n(&s->m->got, s->got, __ATOMIC_RELEASE);
    return m;
}

/* @n frames for output @d at its frame @at; nothing plays on it: its ring is
 * silent there already */
static void mix_chunk(Device *d, unsigned long long at, unsigned n)
{
    bool any = false;
    for (int i = 0; i < STREAMS; i++) {
        Stream *s = &g_s[i];
        if (!s->m || s->input || !s->m->running || DeviceFor(false, s->m->device) != d) continue;
        if (!any) memset(g_acc, 0, (size_t)n * 2 * sizeof(int));
        unsigned m = mix_stream(s, d->rate, n);
        if (!m) continue;
        any = true;
        s->mixed_on = d->id;
        s->end = at + m;
    }
    if (!any) return;
    for (unsigned j = 0; j < n * 2; j++) {
        int v = d->vol.mute ? 0 : (int)((long long)g_acc[j] * (int)(j & 1 ? d->vol.r : d->vol.l) >> 16);
        g_io[j] = (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    NovaSoundIo io = { d->id, n, at, (ULONG_PTR)g_io };
    NtNovaAudioCtl(g_cards, SOUND_PLAY, 0, &io);
}

static void play(Device *d)
{
    unsigned long long target = d->at + d->rate * (unsigned long long)NOVASOUND_LEAD_MS / 1000;
    if (d->write < d->at) d->write = d->at;                     /* fell behind: what was missed is skipped */
    while (d->write < target) {
        unsigned n = (unsigned)min(target - d->write, CHUNK);
        mix_chunk(d, d->write, n);
        d->write += n;
    }
}

/* Where @s is, for its program */
static void tell(Stream *s, ULONGLONG when)
{
    NovaSoundShare *m = s->m;
    unsigned ahead = 0, rate = 0;
    int n;
    Device *d = Devices(&n);
    for (int i = 0; i < n; i++) {
        if (d[i].input || d[i].id != s->mixed_on) continue;
        rate = d[i].rate;
        ahead = s->end > d[i].at ? (unsigned)(s->end - d[i].at) : 0;
    }
    __atomic_store_n(&m->seq, m->seq | 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    m->at_take = s->take;
    m->mixed = s->got;
    m->ahead = ahead;
    m->device_rate = rate;
    m->when = when;
    __atomic_store_n(&m->seq, (m->seq | 1) + 1, __ATOMIC_RELEASE);
}

/* -----------------------------------------------------------------------
 * Recording
 * ----------------------------------------------------------------------- */
static void put_frame(Stream *s, int l, int r)
{
    short *d = ring(s, s->put++);
    d[0] = (short)l;
    d[1] = (short)r;
}

/* An input frame of @ch channels as stereo: the even channels' mean on
 * the left, the odd ones' on the right (a microphone array's pairs), a
 * mono one on both */
static void in_frame(const short *f, unsigned ch, int *l, int *r)
{
    if (ch == 2) { *l = f[0]; *r = f[1]; return; }
    if (ch == 1) { *l = *r = f[0]; return; }
    int sum[2] = { 0, 0 };
    for (unsigned c = 0; c < ch; c++) sum[c & 1] += f[c];
    *l = sum[0] / (int)((ch + 1) / 2);
    *r = sum[1] / (int)(ch / 2);
}

static void give(Stream *s, const Device *d, unsigned n)
{
    unsigned sr = rate_of(s), rate = d->rate;
    unsigned vl = d->vol.mute ? 0 : (unsigned)((unsigned long long)d->vol.l * volume(s->m->left) >> 16);
    unsigned vr = d->vol.mute ? 0 : (unsigned)((unsigned long long)d->vol.r * volume(s->m->right) >> 16);
    for (unsigned f = 0; f < n; f++) {
        int l, r;
        in_frame(g_io + (size_t)f * d->channels, d->channels, &l, &r);
        l = (int)((long long)l * vl >> 16);
        r = (int)((long long)r * vr >> 16);
        if (sr == rate) {
            put_frame(s, l, r);
            continue;
        }
        /* each stream frame that falls between the last input frame and
         * this one (@phase: 1/(stream rate) of an input frame) */
        for (; s->phase < sr; s->phase += rate)
            put_frame(s, s->a[0] + (int)((long long)(l - s->a[0]) * s->phase / sr), s->a[1] + (int)((long long)(r - s->a[1]) * s->phase / sr));
        s->phase -= sr;
        s->a[0] = l;
        s->a[1] = r;
    }
    __atomic_store_n(&s->m->put, s->put, __ATOMIC_RELEASE);
}

static bool records_from(const Stream *s, const Device *d) { return s->m && s->input && s->m->running && DeviceFor(true, s->m->device) == d; }

static void record(Device *d)
{
    bool want = false;
    for (int i = 0; i < STREAMS && !want; i++) want = records_from(&g_s[i], d);
    if (want != d->run) {
        d->run = want;
        NtNovaAudioCtl(g_cards, SOUND_RECORD, d->id, (void *)(ULONG_PTR)want);
    }
    if (!want) return;
    unsigned most = NOVASOUND_IO / 2 / d->channels;
    for (;;) {
        NovaSoundIo io = { d->id, most, 0, (ULONG_PTR)g_io };
        LONG_PTR n = NtNovaAudioCtl(g_cards, SOUND_RECORDED, 0, &io);
        if (n <= 0) return;
        for (int i = 0; i < STREAMS; i++) if (records_from(&g_s[i], d)) give(&g_s[i], d, (unsigned)n);
        if (n < (LONG_PTR)most) return;
    }
}

/* ----------------------------------------------------------------------- */
void Mix(ULONGLONG when, unsigned ms)
{
    static unsigned ticks;
    bool look = ++ticks % 10 == 0;
    int n;
    Device *d = Devices(&n);
    for (int i = 0; i < STREAMS; i++) {
        Stream *s = &g_s[i];
        if (!s->m) continue;
        if (s->m->closed || (look && WaitForSingleObject(s->program, 0) == WAIT_OBJECT_0)) { leave(s); continue; }
        unsigned take = __atomic_load_n(&s->m->take, __ATOMIC_ACQUIRE);
        if (!s->input && take != s->take) {                     /* flushed, or at another rate */
            s->take = take;
            s->got = s->m->skip;
            s->phase = 0;
            s->a[0] = s->a[1] = s->b[0] = s->b[1] = 0;
            s->mixed_on = 0;
        }
    }
    for (int k = 0; k < n; k++) if (d[k].input) record(&d[k]); else play(&d[k]);
    for (int i = 0; i < STREAMS; i++) {
        if (!g_s[i].m) continue;
        if (!g_s[i].input) tell(&g_s[i], when);
        g_s[i].m->beat = ms;
    }
}
