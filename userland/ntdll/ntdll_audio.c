#define NOVA_BUILD_NTDLL
/*
 * ntdll_audio.c — a program's streams of sound (novasound.h): winmm,
 * mmdevapi, dsound, xaudio2 and Beep play and record through these
 *
 * A stream is memory shared with the mixer, audiodg.exe: queueing sound and
 * asking where it is are no system calls.  When the mixer was started again
 * the stream is announced to it again, and goes on where it was.
 */
#include <winternl.h>
#include <winnt.h>
#include <novasound.h>

void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);

#define RATE        48000
#define MOST        (RATE * 2)                  /* frames a stream can hold */
#define STREAMS     64
#define WAIT_MS     3000                        /* a program waits this long for the mixer... */
#define START_MS    30000                       /* ... and this long while the services are being started */
#define AWAY_MS     1000                        /* the mixer was not seen for this long: is it another one? */

typedef struct {
    RTL_SRWLOCK     lock;
    NovaSoundShare *m;                          /* NULL: free */
    HANDLE          section;
    ULONGLONG       written, read, dropped;     /* since the last flush */
    unsigned        seen;                       /* recording: @put when it was last looked at */
    unsigned        got;                        /* recording: read up to here */
    ULONGLONG       played;                     /* playing: the furthest it was said to be */
    ULONG           tried;                      /* when it was last announced */
} Stream;
static Stream g_s[STREAMS];
static RTL_SRWLOCK g_lock;                      /* (taking a free one) */

typedef struct { ULONGLONG written, consumed, played; ULONG queued, capacity, running, latency; } Status;
typedef struct { ULONG present, rate; char name[96]; } Default;
typedef struct { ULONG count; struct { ULONG id, is_default; char name[96]; } dev[NOVASOUND_EACH]; } Devices;

/* (the service's @beat is this clock too) */
static ULONG ms_now(void)
{
    LARGE_INTEGER c, f;
    NtQueryPerformanceCounter(&c, &f);
    return (ULONG)((ULONGLONG)c.QuadPart / ((ULONGLONG)f.QuadPart / 1000));
}

static void nap(int ms)
{
    LARGE_INTEGER t;
    t.QuadPart = -10000LL * ms;
    NtDelayExecution(FALSE, &t);
}

/* -----------------------------------------------------------------------
 * The service
 * ----------------------------------------------------------------------- */
static BOOL ask_once(NovaSoundAsk *q)
{
    static const WCHAR name[] = L"\\Device\\NamedPipe\\NovaAudio";
    UNICODE_STRING n = { sizeof(name) - sizeof(WCHAR), sizeof(name), (PWSTR)name };
    OBJECT_ATTRIBUTES oa = { sizeof(oa), NULL, &n, OBJ_CASE_INSENSITIVE, NULL, NULL };
    IO_STATUS_BLOCK io;
    HANDLE p = NULL;
    if (!NT_SUCCESS(NtCreateFile(&p, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, &oa, &io, NULL, 0, 0, FILE_OPEN,
                                 FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0))) return FALSE;
    BOOL ok = NT_SUCCESS(NtWriteFile(p, NULL, NULL, NULL, &io, q, sizeof(*q), NULL, NULL)) &&
              NT_SUCCESS(NtReadFile(p, NULL, NULL, NULL, &io, q, sizeof(*q), NULL, NULL)) && io.Information == sizeof(*q);
    NtClose(p);
    return ok;
}

/* services.exe has not started all of them yet: just after the sign-in
 * (SC_AutoStartComplete is Windows' event too) */
static BOOL services_starting(void)
{
    static const WCHAR name[] = L"\\BaseNamedObjects\\SC_AutoStartComplete";
    UNICODE_STRING n = { sizeof(name) - sizeof(WCHAR), sizeof(name), (PWSTR)name };
    OBJECT_ATTRIBUTES oa = { sizeof(oa), NULL, &n, OBJ_CASE_INSENSITIVE, NULL, NULL };
    LARGE_INTEGER t = { 0 };
    HANDLE h = NULL;
    NTSTATUS st = NtOpenEvent(&h, SYNCHRONIZE, &oa);
    if (!NT_SUCCESS(st)) return st == (NTSTATUS)0xC0000034;     /* OBJECT_NAME_NOT_FOUND: it has not even begun */
    st = NtWaitForSingleObject(h, FALSE, &t);
    NtClose(h);
    return st != 0;
}

/* TRUE: it answered yes.  It may be starting, or starting again: a program
 * waits for it once */
static BOOL ask(NovaSoundAsk *q)
{
    static volatile LONG away;
    NovaSoundAsk with = *q;
    ULONG since = ms_now();
    while (!ask_once(q)) {
        *q = with;
        ULONG waited = ms_now() - since;
        if (away || waited > START_MS || (waited > WAIT_MS && !services_starting())) { away = 1; return FALSE; }
        nap(20);
    }
    away = 0;
    return q->ok != 0;
}

static BOOL devices(BOOL input, NovaSoundAsk *q)
{
    memset(q, 0, sizeof(*q));
    q->op = SOUNDC_DEVICES;
    q->input = input;
    return ask(q) && q->count <= NOVASOUND_EACH;
}

/* Device @id (0: the default) of a direction; NULL if it is not there */
static const NovaSoundDevice *device(BOOL input, ULONG id, NovaSoundAsk *q)
{
    if (!devices(input, q)) return NULL;
    for (ULONG i = 0; i < q->count; i++)
        if (id ? q->device[i].id == id : q->device[i].is_default) return &q->device[i];
    return NULL;
}

static BOOL announce(Stream *s, BOOL wait)
{
    NovaSoundAsk q;
    memset(&q, 0, sizeof(q));
    q.op = SOUNDC_OPEN;
    q.input = s->m->input;
    q.section = (ULONG_PTR)s->section;
    s->tried = ms_now();
    return wait ? ask(&q) : ask_once(&q) && q.ok;
}

/* The mixer goes on ticking; when it has not for a while it may have been
 * started again and know nothing of @s */
static void look_after(Stream *s)
{
    ULONG now = ms_now();
    if ((LONG)(now - s->m->beat) > AWAY_MS && now - s->tried > AWAY_MS / 2) announce(s, FALSE);
}

/* -----------------------------------------------------------------------
 * Streams
 * ----------------------------------------------------------------------- */
static short *ring(const NovaSoundShare *m) { return (short *)((char *)m + NOVASOUND_FRAMES); }

/* Stream @h, locked; NULL if there is none */
static Stream *take(INT_PTR h)
{
    if (h < 1 || h > STREAMS) return NULL;
    Stream *s = &g_s[h - 1];
    RtlAcquireSRWLockExclusive(&s->lock);
    if (s->m) return s;
    RtlReleaseSRWLockExclusive(&s->lock);
    return NULL;
}

static void drop(Stream *s)
{
    if (s->m) {
        s->m->closed = 1;
        NtUnmapViewOfSection(NtCurrentProcess(), s->m);
        s->m = NULL;
    }
    if (s->section) NtClose(s->section);
    s->section = NULL;
}

NTSYSAPI INT_PTR NTAPI NovaAudioOpen(ULONG frames)
{
    BOOL input = (frames & 0x80000000u) != 0;
    Stream *s = NULL;
    frames &= 0x7FFFFFFFu;
    if (!frames) frames = RATE / 2;
    if (frames > MOST) frames = MOST;
    if (frames < 1024) frames = 1024;
    ULONG room = 2048;
    while (room < frames * 2) room *= 2;

    RtlAcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < STREAMS && !s; i++) {
        s = take(i + 1);
        if (!s) { s = &g_s[i]; RtlAcquireSRWLockExclusive(&s->lock); if (!s->m) break; }
        RtlReleaseSRWLockExclusive(&s->lock);
        s = NULL;
    }
    RtlReleaseSRWLockExclusive(&g_lock);
    if (!s) return 0;

    LARGE_INTEGER size;
    PVOID base = NULL;
    SIZE_T view = 0;
    size.QuadPart = NOVASOUND_FRAMES + (LONGLONG)room * 4;
    s->written = s->read = s->dropped = s->played = 0;
    s->seen = s->got = 0;
    s->section = NULL;
    BOOL ok = NT_SUCCESS(NtCreateSection(&s->section, 0xF001F /* SECTION_ALL_ACCESS */, NULL, &size, PAGE_READWRITE, 0x8000000 /* SEC_COMMIT */, NULL)) &&
              NT_SUCCESS(NtMapViewOfSection(s->section, NtCurrentProcess(), &base, 0, 0, NULL, &view, 1 /* ViewShare */, 0, PAGE_READWRITE));
    if (ok) {
        s->m = base;
        s->m->room = room;
        s->m->holds = frames;
        s->m->input = input;
        s->m->rate = RATE;
        s->m->left = s->m->right = NOVASOUND_FULL;
        s->m->beat = ms_now();
        ok = announce(s, TRUE);
    }
    if (!ok) drop(s);
    RtlReleaseSRWLockExclusive(&s->lock);
    return ok ? s - g_s + 1 : 0;
}

NTSYSAPI void NTAPI NovaAudioClose(INT_PTR h)
{
    Stream *s = take(h);
    if (!s) return;
    drop(s);
    RtlReleaseSRWLockExclusive(&s->lock);
}

/* Frames that wait in a playing stream; never more than it holds, whatever
 * the service says */
static unsigned waiting(const NovaSoundShare *m)
{
    unsigned n, got = m->at_take == m->take ? m->got : m->skip;       /* (flushed, and the service has not seen it) */
    n = m->put - got;
    return n > m->holds ? m->holds : n;
}

NTSYSAPI LONG_PTR NTAPI NovaAudioWrite(INT_PTR h, const void *frames, ULONG n)
{
    Stream *s = take(h);
    if (!s) return -1;
    NovaSoundShare *m = s->m;
    unsigned put = m->put, room = m->room, fits = m->holds - waiting(m), behind = room - (put - m->got);
    look_after(s);
    if (n > fits) n = fits;
    if (n > behind) n = behind > room ? 0 : behind;                 /* (two flushes at once: what the service still has to pass) */
    for (ULONG done = 0; done < n; ) {
        unsigned at = (put + done) & (room - 1), k = n - done;
        if (k > room - at) k = room - at;
        memcpy(ring(m) + (SIZE_T)at * 2, (const short *)frames + (SIZE_T)done * 2, (SIZE_T)k * 4);
        done += k;
    }
    __atomic_store_n(&m->put, put + n, __ATOMIC_RELEASE);
    s->written += n;
    RtlReleaseSRWLockExclusive(&s->lock);
    return n;
}

/* A recording stream: what came since it was last looked at, the oldest
 * dropped when it holds no more; how many frames wait */
static unsigned recorded(Stream *s)
{
    unsigned put = __atomic_load_n(&s->m->put, __ATOMIC_ACQUIRE), n;
    s->written += put - s->seen;
    s->seen = put;
    n = put - s->got;
    if (n > s->m->holds) {
        s->dropped += n - s->m->holds;
        s->got = put - s->m->holds;
        n = s->m->holds;
    }
    return n;
}

static LONG_PTR read_frames(Stream *s, ULONG n, short *out)
{
    NovaSoundShare *m = s->m;
    unsigned have = m->input ? recorded(s) : 0, room = m->room;
    if (n > have) n = have;
    for (ULONG done = 0; done < n; ) {
        unsigned at = (s->got + done) & (room - 1), k = n - done;
        if (k > room - at) k = room - at;
        memcpy(out + (SIZE_T)done * 2, ring(m) + (SIZE_T)at * 2, (SIZE_T)k * 4);
        done += k;
    }
    s->got += n;
    s->read += n;
    return n;
}

static void status(Stream *s, Status *st)
{
    NovaSoundShare *m = s->m;
    st->capacity = m->holds;
    st->running = m->running;
    if (m->input) {
        st->queued = recorded(s);
        st->written = s->written;
        st->consumed = s->read;
        st->played = s->dropped;
        st->latency = m->rate * NOVASOUND_TICK_MS / 1000;
        return;
    }
    unsigned seq, at_take, mixed, ahead, rate;
    ULONGLONG when;
    LARGE_INTEGER now, f;
    do {
        while ((seq = __atomic_load_n(&m->seq, __ATOMIC_ACQUIRE)) & 1) NtYieldExecution();
        at_take = m->at_take; mixed = m->mixed; ahead = m->ahead; rate = m->device_rate; when = m->when;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
    } while (m->seq != seq);
    st->written = s->written;
    st->latency = m->rate * NOVASOUND_LEAD_MS / 1000;
    ULONGLONG in_ring = 0;                                   /* its frames that were mixed */
    if (at_take == m->take && m->put - mixed <= s->written) in_ring = s->written - (m->put - mixed);
    /* what was not mixed yet counts as queued, though the mixer may have it in hand */
    st->consumed = in_ring;
    st->queued = (ULONG)(s->written - in_ring);
    NtQueryPerformanceCounter(&now, &f);
    if (ahead && rate && f.QuadPart) {                       /* the device played on since the tick (it stops with the mixer) */
        ULONGLONG on = (ULONGLONG)now.QuadPart > when ? ((ULONGLONG)now.QuadPart - when) * rate / f.QuadPart : 0;
        ahead = on < ahead ? ahead - (unsigned)on : 0;
        ahead = (unsigned)((ULONGLONG)ahead * m->rate / rate);
    } else ahead = 0;
    ULONGLONG played = in_ring > ahead ? in_ring - ahead : 0;
    if (played > s->played) s->played = played;              /* (never back) */
    st->played = s->played;
}

static void flush(Stream *s)
{
    NovaSoundShare *m = s->m;
    if (m->input) {
        s->seen = s->got = m->put;
    } else {
        m->skip = m->put;
        __atomic_store_n(&m->take, m->take + 1, __ATOMIC_RELEASE);
    }
    s->written = s->read = s->dropped = s->played = 0;
}

/* NovaAudioCtl(h, op, arg, out):
 *   0 status -> Status           1 run (arg 1) / pause (arg 0)
 *   2 flush                      3 set volume (arg: left | right << 16, 0..0xFFFF each)
 *   4 get volume -> ULONG[2] (0..65536)  5 the default output (h unused) -> Default
 *   6 read up to @arg recorded frames into @out: how many
 *   7 the default input (h unused) -> Default
 *   8 set a device's volume (h unused, arg = input | device id << 1, id 0: the default) from @out:
 *     ULONG[3] { left, right (0..65536), mute }; -1 if there is no such device
 *   9 get it (h unused, arg as for 8) -> ULONG[3]
 *  10 the devices (h unused, arg = input) -> Devices, oldest first
 *  11 make device @arg the default (h unused; @out = input, as a number): Settings' choice
 *  12 play stream @h on (or record it from) device @arg (0: the default)
 *  13 stream @h's frames are at @arg Hz (8,000 to 384,000; 48,000 until set)
 * Returns 0, or -1. */
NTSYSAPI LONG_PTR NTAPI NovaAudioCtl(INT_PTR h, ULONG op, ULONG_PTR arg, void *out)
{
    NovaSoundAsk q;
    const NovaSoundDevice *d;
    if (op == 5 || op == 7) {
        Default *v = out;
        memset(v, 0, sizeof(*v));
        v->rate = RATE;
        d = device(op == 7, 0, &q);
        if (!d) return 0;
        v->present = 1;
        v->rate = d->rate;
        memcpy(v->name, d->name, sizeof(v->name));
        return 0;
    }
    if (op == 8 || op == 11) {
        const ULONG *v = out;
        memset(&q, 0, sizeof(q));
        q.op = op == 8 ? SOUNDC_VOLUME : SOUNDC_DEFAULT;
        q.input = op == 8 ? arg & 1 : out != NULL;
        q.id = (unsigned)(op == 8 ? arg >> 1 : arg);
        if (op == 8) { q.left = v[0]; q.right = v[1]; q.mute = v[2] != 0; }
        return ask(&q) ? 0 : -1;
    }
    if (op == 9) {
        ULONG *v = out;
        d = device(arg & 1, (ULONG)(arg >> 1), &q);
        v[0] = d ? d->left : NOVASOUND_FULL;
        v[1] = d ? d->right : NOVASOUND_FULL;
        v[2] = d && d->mute;
        return 0;
    }
    if (op == 10) {
        Devices *l = out;
        memset(l, 0, sizeof(*l));
        if (!devices(arg & 1, &q)) return 0;
        l->count = q.count;
        for (ULONG i = 0; i < q.count; i++) {
            l->dev[i].id = q.device[i].id;
            l->dev[i].is_default = q.device[i].is_default;
            memcpy(l->dev[i].name, q.device[i].name, sizeof(l->dev[i].name));
        }
        return 0;
    }
    Stream *s = take(h);
    LONG_PTR r = 0;
    if (!s) return -1;
    NovaSoundShare *m = s->m;
    look_after(s);
    switch (op) {
    case 0: status(s, out); break;
    case 1: m->running = arg != 0; break;
    case 2: flush(s); break;
    case 3:
        m->left = (unsigned)(arg & 0xFFFF) + (unsigned)(arg >> 15 & 1);                     /* 0xFFFF -> 65536 */
        m->right = (unsigned)(arg >> 16 & 0xFFFF) + (unsigned)(arg >> 31 & 1);
        break;
    case 4: ((ULONG *)out)[0] = m->left; ((ULONG *)out)[1] = m->right; break;
    case 6: r = read_frames(s, (ULONG)arg, out); break;
    case 12:
        if (arg && !device(m->input, (ULONG)arg, &q)) r = -1;
        else m->device = (unsigned)arg;
        break;
    case 13:
        if (arg < 8000 || arg > 384000) { r = -1; break; }
        m->rate = (unsigned)arg;
        if (m->input) break;
        if (m->at_take == m->take) m->skip = m->got;
        __atomic_store_n(&m->take, m->take + 1, __ATOMIC_RELEASE);
        break;
    default: r = -1;
    }
    RtlReleaseSRWLockExclusive(&s->lock);
    return r;
}
