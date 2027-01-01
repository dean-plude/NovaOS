/* The mixer around headset.c, for tests/tools/test_headset.py, which is the
 * kernel (@ctl) and has a headset */
#include "../../../userland/programs/audiodg/audiodg.h"
#include <stdarg.h>

SRWLOCK g_lock = SRWLOCK_INIT;
INT_PTR g_cards = 1;
static LONG_PTR (*g_ctl)(unsigned op, unsigned long long arg, void *p);
static void (*g_say)(const char *line);

LONG_PTR NtNovaAudioCtl(INT_PTR h, unsigned op, unsigned long long arg, void *p) { (void)h; return g_ctl(op, arg, p); }

void Say(const char *fmt, ...)
{
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g_say(line);
}

void start(LONG_PTR (*ctl)(unsigned, unsigned long long, void *), void (*say)(const char *))
{
    g_ctl = ctl;
    g_say = say;
    CloseHandle(CreateThread(NULL, 0, Headsets, NULL, 0, NULL));
}

void cards(NovaSoundState *s)
{
    AcquireSRWLockExclusive(&g_lock);
    s->count = 0;
    HeadsetCards(s);
    ReleaseSRWLockExclusive(&g_lock);
}

LONG_PTR card(unsigned op, unsigned id, void *arg)
{
    AcquireSRWLockExclusive(&g_lock);
    LONG_PTR r = CardCtl(op, id, arg);
    ReleaseSRWLockExclusive(&g_lock);
    return r;
}
