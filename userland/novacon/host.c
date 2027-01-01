/*
 * host.c — novacon.dll: between the kernel, which passes on what the
 * programs on a console write and ask (novacon.h), and the terminal that
 * shows it
 *
 * What comes from the kernel is taken in order, by the host's own thread or
 * by a caller that wants what is there now, and what the terminal is to draw
 * waits in a buffer until it reads it.  While that holds more than OUT_ENOUGH
 * nothing more is taken, so a program that writes faster than its terminal
 * draws waits in the kernel.  The buffer grows past that when a call or a key
 * draws more: nothing here waits for the terminal.
 */
#include <windows.h>
#include <winternl.h>
#include <stdlib.h>
#include <string.h>
#include <novacon.h>
#include "con.h"

#define OUT_ENOUGH (64 * 1024)
#define ASK_SIZE   (sizeof(NovaConAsk) + 16 * 1024)

typedef struct {
    ConHost  h;                                          /* (first) */
    HANDLE   console, thread;
    HANDLE   wake, ready;                                /* the thread's; the terminal's (ConHostOutput) */
    CRITICAL_SECTION lock;                               /* all that follows, and @h */
    char    *ask;                                        /* what the kernel passed on last */
    ULONG    ask_size;
    char    *out;
    size_t   out_at, out_n, out_size;                    /* output not read yet: @out_n bytes at @out_at */
    BOOL     ended;
    volatile LONG closing;
} Host;

static NTSTATUS call(Host *o, ULONG op, void *buf, ULONG len, ULONG *res)
{
    return NtNovaConsole(o->console, op, buf, len, res);
}

/* -----------------------------------------------------------------------
 * For screen.c and keys.c, which run with the lock held
 * ----------------------------------------------------------------------- */
void ConPut(ConHost *h, const char *data, int len)
{
    Host *o = (Host *)h;
    size_t n = (size_t)len;
    if (o->out_at + o->out_n + n > o->out_size) {
        size_t size = o->out_size ? o->out_size : OUT_ENOUGH;
        while (size < o->out_n + n) size *= 2;
        char *to = size == o->out_size ? o->out : malloc(size);
        if (!to) return;                                 /* (out of memory: the cells have it) */
        if (o->out_n) memmove(to, o->out + o->out_at, o->out_n);
        if (to != o->out) free(o->out);
        o->out = to;
        o->out_size = size;
        o->out_at = 0;
    }
    memcpy(o->out + o->out_at + o->out_n, data, n);
    if (!o->out_n && n) SetEvent(o->ready);
    o->out_n += n;
}

uint32_t ConInputMode(ConHost *h)
{
    ULONG mode = 0;
    call((Host *)h, CON_SERVE_MODE, NULL, 0, &mode);
    return mode;
}

bool ConRubout(ConHost *h)
{
    ULONG done = 0;
    return NT_SUCCESS(call((Host *)h, CON_SERVE_RUBOUT, NULL, 0, &done)) && done;
}

void ConKey(ConHost *h, uint16_t vk, uint16_t ch, uint32_t ctrl)
{
    NovaConKey k[2];
    ULONG put = 0;
    for (int i = 0; i < 2; i++) k[i] = (NovaConKey){ .type = 1, .down = !i, .repeat = 1, .vk = vk, .ch = ch, .ctrl = ctrl };
    call((Host *)h, CON_HOST_KEYS, k, 2, &put);
}

/* -----------------------------------------------------------------------
 * What the kernel passes on
 * ----------------------------------------------------------------------- */
/* The answer goes where the end of the question was, before its data */
static void answer(Host *o, NovaConAsk a, uint32_t status, uint32_t result, ULONG len)
{
    NovaConAnswer r = { a.seq, status, result };
    char *at = o->ask + sizeof(NovaConAsk) - sizeof(r);
    memcpy(at, &r, sizeof(r));
    call(o, CON_SERVE_ANSWER, at, (ULONG)sizeof(r) + len, NULL);
}

/* (lock held) everything that waits, unless the terminal has enough to draw */
static void take(Host *o)
{
    while (!o->ended && o->out_n < OUT_ENOUGH) {
        ULONG need = 0;
        NovaConAsk a;
        if (!NT_SUCCESS(call(o, CON_SERVE_NEXT, o->ask, o->ask_size, &need))) a.op = CON_ASK_END;
        else memcpy(&a, o->ask, sizeof(a));
        if (a.op == CON_ASK_NONE) return;
        if (a.op == CON_ASK_END) {
            o->ended = TRUE;
            SetEvent(o->ready);
            return;
        }
        if (need > o->ask_size) {                        /* (WriteConsoleOutput and the like, with many cells) */
            char *more = malloc(need);
            if (!more) { answer(o, a, 0xC0000017u, 0, 0); continue; }
            free(o->ask);
            o->ask = more;
            o->ask_size = need;
            continue;
        }
        char *data = o->ask + sizeof(a);
        o->h.out_mode = a.out_mode;
        if (a.op == CON_ASK_TEXT) ConScreenText(&o->h, a.screen, data, (int)a.len);
        else if (a.op == CON_ASK_CLOSED) ConScreenClosed(&o->h, a.screen);
        else {
            uint32_t result, status = ConScreenCall(&o->h, a.screen, a.op, a.value, data, a.len, &result);
            answer(o, a, status, result, a.op == CON_SCREEN_WRITE_CELLS && a.len > sizeof(ConRequest) ? sizeof(ConRequest) : a.len);
        }
    }
}

static DWORD WINAPI serve(LPVOID arg)
{
    Host *o = arg;
    HANDLE any[2] = { o->wake, o->console };
    while (!o->closing) {
        WaitForMultipleObjects(2, any, FALSE, INFINITE);
        if (o->closing) break;
        EnterCriticalSection(&o->lock);
        take(o);
        BOOL full = o->out_n >= OUT_ENOUGH, ended = o->ended;
        LeaveCriticalSection(&o->lock);
        if (ended) break;
        if (full) WaitForSingleObject(o->wake, INFINITE);   /* (ConHostRead) */
    }
    return 0;
}

/* -----------------------------------------------------------------------
 * For the terminal (novaconhost.h)
 * ----------------------------------------------------------------------- */
ConHost *ConHostNew(void *console, int cols, int rows, int crlf)
{
    Host *o = calloc(1, sizeof(*o));
    if (!o) return NULL;
    InitializeCriticalSection(&o->lock);
    o->console = console;
    o->h.cols = (uint16_t)cols;
    o->h.rows = (uint16_t)rows;
    o->h.crlf = crlf != 0;
    o->ask_size = ASK_SIZE;
    o->ask = malloc(ASK_SIZE);
    o->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    o->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (o->ask && o->wake && o->ready && ConScreensNew(&o->h)) o->thread = CreateThread(NULL, 0, serve, o, 0, NULL);
    if (o->thread) return &o->h;
    ConHostEnd(&o->h);
    return NULL;
}

void ConHostEnd(ConHost *h)
{
    Host *o = (Host *)h;
    if (!o) return;
    InterlockedExchange(&o->closing, 1);
    if (o->thread) {
        SetEvent(o->wake);
        WaitForSingleObject(o->thread, INFINITE);
        CloseHandle(o->thread);
    }
    if (o->wake) CloseHandle(o->wake);
    if (o->ready) CloseHandle(o->ready);
    ConScreensFree(h);
    DeleteCriticalSection(&o->lock);
    free(o->ask);
    free(o->out);
    free(o);
}

void *ConHostOutput(ConHost *h) { return ((Host *)h)->ready; }

int ConHostRead(ConHost *h, char *buf, int cap)
{
    Host *o = (Host *)h;
    EnterCriticalSection(&o->lock);
    BOOL full = o->out_n >= OUT_ENOUGH;
    take(o);
    int n = o->out_n < (size_t)cap ? (int)o->out_n : cap;
    if (n) memcpy(buf, o->out + o->out_at, (size_t)n);
    o->out_at += (size_t)n;
    o->out_n -= (size_t)n;
    if (!o->out_n) {
        o->out_at = 0;
        if (!o->ended) ResetEvent(o->ready);
        else if (!n) n = -1;
    }
    if (full && o->out_n < OUT_ENOUGH) SetEvent(o->wake);
    LeaveCriticalSection(&o->lock);
    return n;
}

void ConHostInput(ConHost *h, const char *data, int len)
{
    Host *o = (Host *)h;
    EnterCriticalSection(&o->lock);
    take(o);                                             /* (a prompt comes before what is typed at it) */
    ConKeys(h, data, len);
    LeaveCriticalSection(&o->lock);
}

long ConHostResize(ConHost *h, int cols, int rows, int redraw)
{
    Host *o = (Host *)h;
    NTSTATUS s = 0;
    EnterCriticalSection(&o->lock);
    if (cols != h->cols || rows != h->rows) {
        s = call(o, CON_HOST_RESIZE, NULL, (ULONG)(USHORT)cols | (ULONG)(USHORT)rows << 16, NULL);
        if (NT_SUCCESS(s)) {
            h->cols = (uint16_t)cols;
            h->rows = (uint16_t)rows;
            ConScreenResized(h, redraw != 0);
        }
    }
    LeaveCriticalSection(&o->lock);
    return s;
}

unsigned ConHostCursor(ConHost *h)
{
    Host *o = (Host *)h;
    EnterCriticalSection(&o->lock);
    unsigned cursor = h->cursor;
    LeaveCriticalSection(&o->lock);
    return cursor;
}
