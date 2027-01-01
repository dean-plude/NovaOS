/*
 * um_console.c — consoles: a program's standard input/output ↔ the program
 * that shows it
 *
 * A console's host (the Terminal, or whoever called CreatePseudoConsole)
 * keeps its screen buffers and draws them: userland/novacon.  Here is what
 * lies between it and the programs on the console:
 *
 * Output is a ring with one reader (the host) and writers taking turns
 * (out_lock: programs' threads, without the big kernel lock); a program
 * that writes faster than the host reads waits.  A call on a screen buffer
 * (its size, its cells, the cursor) is asked of the host once it has taken
 * what was written before, and the program waits for the answer.
 *
 * Input is a queue of Windows input records (INPUT_RECORD: key events,
 * and whatever programs add with WriteConsoleInput).  The host adds
 * them: a whole line at a time while the program reads in line mode (the
 * Terminal edits the line), each key as it is pressed in raw mode.  Reads
 * in line mode wait for Enter; raw reads take whatever characters are
 * there; ReadConsoleInput takes the records themselves.  The console's
 * object (UO_CONSOLE) is signaled while records are queued, so programs
 * can wait on their input handle.
 */

#include "um_internal.h"
#include "../../userland/include/novacon.h"
#include "../ke/printf.h"
#include "../ke/probe.h"
#include "../ke/waitq.h"
#include "../mm/vmm.h"
#include "../lib/string.h"

#define OUT_SIZE  (64 * 1024)
#define IN_RECS   16384                         /* two lines of 8,191 characters (the Terminal's longest) */
#define CON_SCREENS 8
#define CON_NEWLINE_NO_RETURN 0x0008     /* DISABLE_NEWLINE_AUTO_RETURN */

struct UmConsole {
    volatile int    refs;
    char            out[OUT_SIZE];
    volatile UINT32 out_head, out_tail;      /* head: next write, tail: next read */
    UINT32          out_screen;              /* the screen buffer all of @out is for */
    UmLock          out_lock;                /* one writer or caller at a time */
    UmLock          serve_lock;              /* @call, and one reader of the ring at a time */
    WaitQueue       waitq;                   /* the host took something, or answered */
    struct {
        enum { CALL_NONE, CALL_ASKED, CALL_TAKEN, CALL_ANSWERED } state;
        NovaConAsk  ask;
        void       *data;                    /* the caller's: ask.len bytes, changed by the answer */
        UINT32      status, result;
    } call;
    KSpinLock       in_lock;                 /* the input queue and pend[] */
    WaitQueue       in_waitq;                /* something was typed */
    UmConInput      in[IN_RECS];
    UINT32          in_head, in_tail;
    volatile bool   in_eof;
    char            pend[4];                 /* UTF-8 bytes of a character a read could not fit */
    int             pend_n;
    volatile UINT32 in_mode, out_mode;       /* SetConsoleMode */
    volatile UINT16 cols, rows;              /* the window's size in cells */
    KSpinLock       screen_lock;
    struct {
        UINT32      id, refs;                /* a screen buffer beside the first (0), and its handles */
        bool        closed;                  /* they are gone, and the host has yet to hear of it */
    } screen[CON_SCREENS];
    UINT32          last_screen;             /* (ids are not used again) */
    UmObject       *ob;                      /* UO_CONSOLE: signaled while input is queued */
    UmObject       *out_ob;                  /* the host's handle (not referenced): signaled while
                                                there is something for it or the console has ended */
    volatile bool   out_ended;               /* ClosePseudoConsole: its host stops */
    volatile bool   unread;                  /* its host is gone: nobody reads the output any more */
    volatile UINT32 host_pid;                /* NovaOS's Terminal showing it (CON_HOST_INFO), or 0 */
};

UmConsole *UmConsoleNew(void)
{
    UmConsole *c = kzalloc(sizeof(*c));
    if (!c) return NULL;
    c->ob = kzalloc(sizeof(UmObject));
    if (!c->ob) { kfree(c); return NULL; }
    c->ob->type = UO_CONSOLE;
    c->ob->refs = 1;
    c->ob->ptr  = c;
    c->refs = 1;
    c->in_lock  = c->screen_lock = (KSpinLock)KSPINLOCK_INIT;
    c->waitq    = c->in_waitq = (WaitQueue)WAITQ_INIT;
    c->in_mode  = CON_IN_DEFAULT;
    c->out_mode = CON_OUT_DEFAULT;
    c->cols = 80;
    c->rows = 25;
    return c;
}

UmConsole *um_console_ref(UmConsole *c)
{
    if (c) __atomic_add_fetch(&c->refs, 1, __ATOMIC_ACQ_REL);
    return c;
}

void UmConsoleRelease(UmConsole *c)
{
    if (c && __atomic_sub_fetch(&c->refs, 1, __ATOMIC_ACQ_REL) == 0) {
        IrqState s = ob_lock();
        c->ob->ptr = NULL;                      /* waiters may still hold it */
        ob_unlock(s);
        um_ob_unref(c->ob);
        kfree(c);
    }
}

UmObject *um_console_object(UmConsole *c)
{
    return c ? um_ob_ref(c->ob) : NULL;
}

/* The unfinished line of a detached process, to the kernel log */
void um_console_flush_log(UmProcess *p)
{
    if (!p || !p->log_n) return;
    p->log_line[p->log_n] = 0;
    kprintf("[UM] %s (PID %u, detached): %s\n", p->name, p->pid, p->log_line);
    p->log_n = 0;
}

static bool closed_screen(const UmConsole *c)
{
    for (int i = 0; i < CON_SCREENS; i++) if (c->screen[i].closed) return true;
    return false;
}

/* The host's object is signaled while there is something for it */
static void out_changed(UmConsole *c)
{
    UmObject *o = __atomic_load_n(&c->out_ob, __ATOMIC_ACQUIRE);
    if (!o) return;
    IrqState s = ob_lock();
    bool sig = __atomic_load_n(&c->out_head, __ATOMIC_ACQUIRE) != c->out_tail || c->out_ended ||
               c->call.state == CALL_ASKED || closed_screen(c);
    if (sig && !o->signaled) um_ob_wake(o);
    o->signaled = sig;
    ob_unlock(s);
}

/* Nobody takes what programs write, or answers them */
static bool hostless(const UmConsole *c) { return c->unread || c->out_ended; }

/* Caller holds out_lock: the host has taken all that was written.  False
 * if it never will, or the thread is being ended. */
static bool out_taken(UmConsole *c)
{
    for (;;) {
        UINT32 gen = waitq_gen(&c->waitq);
        if (c->out_tail == c->out_head) return true;
        if (hostless(c) || um_stopping()) return false;
        waitq_wait(&c->waitq, gen, 10);
    }
}

/* @o (NULL: none) is signaled while there is something for the host */
void um_console_set_output_object(UmConsole *c, UmObject *o)
{
    c->unread = !o;                                 /* (first: a writer waiting for room holds the lock) */
    waitq_wake(&c->waitq);
    um_lock(&c->out_lock);
    __atomic_store_n(&c->out_ob, o, __ATOMIC_RELEASE);
    um_unlock(&c->out_lock);
    out_changed(c);
}

/* The process of NovaOS's Terminal that shows @c, or 0 (novacon.h) */
void um_console_set_host(UmConsole *c, UINT32 pid) { c->host_pid = pid; }
UINT32 um_console_host(const UmConsole *c)         { return c->host_pid; }

void um_console_end_output(UmConsole *c)
{
    c->out_ended = true;
    waitq_wake(&c->waitq);
    out_changed(c);
}

/* Program → host */
int um_console_write(UmConsole *c, const char *data, int len)
{
    if (!c) {
        /* No console (a detached process handed its creator's console
         * handles, as Firefox's sandbox does for its child processes):
         * the kernel log, a line at a time.  An unfinished line waits in
         * the process for the rest (VLC writes its log a character at a
         * time) and goes out when it ends or the process does. */
        UmProcess *me = UmCurrent();
        if (!me) return len;
        for (int i = 0; i < len; i++) {
            char ch = data[i];
            if (ch != '\n' && ch != '\r' && me->log_n < (int)sizeof(me->log_line) - 1) me->log_line[me->log_n++] = ch;
            if ((ch == '\n' || me->log_n == (int)sizeof(me->log_line) - 1) && me->log_n) um_console_flush_log(me);
        }
        return len;
    }
    return um_console_write_screen(c, 0, data, len);
}

int um_console_write_screen(UmConsole *c, UINT32 screen, const char *data, int len)
{
    if (!c) return um_console_write(NULL, data, len);
    int done = 0;
    um_lock(&c->out_lock);
    while (done < len) {
        UINT32 gen = waitq_gen(&c->waitq), used = c->out_head - c->out_tail;
        if (hostless(c)) { done = len; break; }         /* (written, and nobody sees it) */
        if (used == OUT_SIZE || (used && c->out_screen != screen)) {
            if (um_stopping()) break;
            out_changed(c);
            waitq_wait(&c->waitq, gen, 10);
            continue;
        }
        UINT32 n = OUT_SIZE - used;
        if (n > (UINT32)(len - done)) n = (UINT32)(len - done);
        for (UINT32 i = 0; i < n; i++) c->out[(c->out_head + i) % OUT_SIZE] = data[done + i];
        c->out_screen = screen;
        __atomic_store_n(&c->out_head, c->out_head + n, __ATOMIC_RELEASE);
        done += (int)n;
    }
    um_unlock(&c->out_lock);
    out_changed(c);
    return done;
}

/* What a console nobody shows answers: an empty screen that takes whatever
 * is written, and has nothing to read back */
static UINT32 hostless_call(UmConsole *c, UINT32 op, void *data, UINT32 len, UINT32 *result)
{
    if (op == CON_SCREEN_READ_TEXT || op == CON_SCREEN_READ_ATTR || op == CON_SCREEN_READ_CELLS) return 0xC0000008u;
    if (op == CON_GET_CURSOR_INFO) *result = 25 | 0x100;
    if (op == CON_SCREEN_INFO) {                        /* NOVA_CONSOLE_SCREEN_INFO (winbase2.h) */
        INT16 w = (INT16)c->cols, h = (INT16)c->rows;
        INT16 info[11] = { w, h, 0, 0, 7, 0, 0, (INT16)(w - 1), (INT16)(h - 1), w, h };
        if (len < sizeof(info)) return 0xC000000Du;
        memcpy(data, info, sizeof(info));
    }
    return 0;
}

/* A call on screen buffer @screen, answered by the host: @op with @value,
 * and the @len bytes at @data, which the answer may change */
UINT32 um_console_call(UmConsole *c, UINT32 screen, UINT32 op, UINT32 value, void *data, UINT32 len, UINT32 *result)
{
    if (!c) return 0xC0000008u;
    um_lock(&c->out_lock);
    um_lock(&c->serve_lock);
    c->call.ask = (NovaConAsk){ .op = op, .screen = screen, .value = value, .len = len, .seq = c->call.ask.seq + 1 };
    c->call.data = data;
    c->call.state = CALL_ASKED;
    um_unlock(&c->serve_lock);
    out_changed(c);
    for (;;) {
        UINT32 gen = waitq_gen(&c->waitq);
        if (__atomic_load_n(&c->call.state, __ATOMIC_ACQUIRE) == CALL_ANSWERED || hostless(c) || um_stopping()) break;
        waitq_wait(&c->waitq, gen, 10);
    }
    um_lock(&c->serve_lock);                            /* (the host may be at @data this moment) */
    UINT32 status = 0xC0000120u;
    if (c->call.state == CALL_ANSWERED) { status = c->call.status; *result = c->call.result; }
    else if (hostless(c)) status = hostless_call(c, op, data, len, result);
    c->call.state = CALL_NONE;
    c->call.data = NULL;
    um_unlock(&c->serve_lock);
    um_unlock(&c->out_lock);
    out_changed(c);
    return status;
}

/* -----------------------------------------------------------------------
 * The host's side (userland/include/novacon.h)
 * ----------------------------------------------------------------------- */
static bool to_user(UINT64 to, const void *from, UINT32 n)
{
    return !n || NT_SUCCESS(CopyToUser((void *)(uintptr_t)to, from, n));
}

/* CON_SERVE_NEXT: the next thing for the host, a NovaConAsk and its data,
 * at @buf; *@res: the bytes it takes (more than @cap: it still waits) */
UINT32 um_console_serve(UmConsole *c, UINT64 buf, UINT32 cap, UINT32 *res)
{
    NovaConAsk a = { .op = CON_ASK_NONE, .out_mode = c->out_mode };
    UINT64 to = buf + sizeof(a);
    if (cap < sizeof(a)) return 0xC000000Du;
    cap -= (UINT32)sizeof(a);
    bool ok = true;
    um_lock(&c->serve_lock);
    UINT32 head = __atomic_load_n(&c->out_head, __ATOMIC_ACQUIRE), n = head - c->out_tail;
    if (n) {
        UINT32 at = c->out_tail % OUT_SIZE;
        if (n > cap) n = cap;
        UINT32 first = n < OUT_SIZE - at ? n : OUT_SIZE - at;
        a = (NovaConAsk){ .op = CON_ASK_TEXT, .screen = c->out_screen, .len = n, .out_mode = c->out_mode };
        ok = to_user(to, c->out + at, first) && to_user(to + first, c->out, n - first);
        if (ok) __atomic_store_n(&c->out_tail, c->out_tail + n, __ATOMIC_RELEASE);
    } else if (c->call.state == CALL_ASKED) {
        UINT32 mode = a.out_mode;
        a = c->call.ask;
        a.out_mode = mode;
        if (a.len <= cap) {
            ok = to_user(to, c->call.data, a.len);
            if (ok) c->call.state = CALL_TAKEN;
        }
    } else if (closed_screen(c)) {
        IrqState s = spin_lock_irqsave(&c->screen_lock);
        for (int i = 0; i < CON_SCREENS; i++) {
            if (!c->screen[i].closed) continue;
            a.op = CON_ASK_CLOSED;
            a.screen = c->screen[i].id;
            c->screen[i].closed = false;
            c->screen[i].id = 0;
            break;
        }
        spin_unlock_irqrestore(&c->screen_lock, s);
    } else if (c->out_ended) a.op = CON_ASK_END;
    *res = (UINT32)sizeof(a) + a.len;
    ok = ok && to_user(buf, &a, sizeof(a));
    um_unlock(&c->serve_lock);
    waitq_wake(&c->waitq);
    out_changed(c);
    return ok ? 0 : UM_STATUS_ACCESS_VIOLATION;
}

/* CON_SERVE_ANSWER: a NovaConAnswer, and what it changes of the call's data */
UINT32 um_console_answer(UmConsole *c, UINT64 buf, UINT32 len)
{
    NovaConAnswer a;
    if (len < sizeof(a)) return 0xC000000Du;
    if (!NT_SUCCESS(CopyFromUser(&a, (const void *)(uintptr_t)buf, sizeof(a)))) return UM_STATUS_ACCESS_VIOLATION;
    len -= (UINT32)sizeof(a);
    um_lock(&c->serve_lock);
    bool ok = (c->call.state == CALL_ASKED || c->call.state == CALL_TAKEN) && c->call.ask.seq == a.seq && len <= c->call.ask.len;   /* (else: given up) */
    if (ok) {
        if (len && !NT_SUCCESS(CopyFromUser(c->call.data, (const void *)(uintptr_t)(buf + sizeof(a)), len))) a.status = 0xC0000120u;
        c->call.status = a.status;
        c->call.result = a.result;
        __atomic_store_n(&c->call.state, CALL_ANSWERED, __ATOMIC_RELEASE);
    }
    um_unlock(&c->serve_lock);
    waitq_wake(&c->waitq);
    return ok ? 0 : 0xC000000Du;
}

/* -----------------------------------------------------------------------
 * Input queue
 * ----------------------------------------------------------------------- */
/* Under in_lock: the object's state follows the queue */
static void in_changed(UmConsole *c)
{
    bool sig = c->in_head != c->in_tail || c->in_eof;
    IrqState s = ob_lock();
    if (sig && !c->ob->signaled) um_ob_wake_boost(c->ob, BOOST_KEYBOARD);   /* (console input, as from the keyboard) */
    c->ob->signaled = sig;
    ob_unlock(s);
    if (sig) waitq_wake_boost(&c->in_waitq, BOOST_KEYBOARD, 0);
}

static bool is_key(const UmConInput *r)  { return r->type == CON_KEY_EVENT; }
static bool key_down(const UmConInput *r) { return r->key.down != 0; }

int UmConsolePushInput(UmConsole *c, const UmConInput *recs, int n)
{
    if (!c) return 0;
    IrqState s = spin_lock_irqsave(&c->in_lock);
    int done = 0;
    for (; done < n && c->in_head - c->in_tail < IN_RECS; done++)
        c->in[c->in_head++ % IN_RECS] = recs[done];
    in_changed(c);
    spin_unlock_irqrestore(&c->in_lock, s);
    return done;
}

void UmConsoleEof(UmConsole *c)
{
    IrqState s = spin_lock_irqsave(&c->in_lock);
    c->in_eof = true;
    in_changed(c);
    spin_unlock_irqrestore(&c->in_lock, s);
}

/* Under in_lock: record @i taken out of the queue */
static void in_remove(UmConsole *c, UINT32 i)
{
    for (UINT32 j = i; j + 1 != c->in_head; j++) c->in[j % IN_RECS] = c->in[(j + 1) % IN_RECS];
    c->in_head--;
}

/* CON_SERVE_RUBOUT: the last character typed on the unfinished line, taken
 * back (with its key release); false when the line is empty */
bool um_console_rubout(UmConsole *c)
{
    IrqState s = spin_lock_irqsave(&c->in_lock);
    bool done = false;
    for (UINT32 i = c->in_head; i != c->in_tail && !done;) {
        i--;
        UmConInput *r = &c->in[i % IN_RECS];
        if (!is_key(r) || !key_down(r) || !r->key.ch) continue;
        if (r->key.ch == '\r') break;
        UINT16 ch = r->key.ch;
        in_remove(c, i);
        r = &c->in[i % IN_RECS];
        if (i != c->in_head && is_key(r) && !key_down(r) && r->key.ch == ch) in_remove(c, i);
        done = true;
    }
    in_changed(c);
    spin_unlock_irqrestore(&c->in_lock, s);
    return done;
}

UINT32 UmConsoleInputMode(UmConsole *c)   { return c->in_mode; }
UINT32 UmConsoleOutputMode(UmConsole *c)  { return c->out_mode; }

void UmConsoleSetSize(UmConsole *c, int cols, int rows)
{
    if (cols == c->cols && rows == c->rows) return;
    c->cols = (UINT16)cols;
    c->rows = (UINT16)rows;
    if (c->in_mode & CON_ENABLE_WINDOW_INPUT) {         /* WINDOW_BUFFER_SIZE_EVENT */
        UmConInput r;
        memset(&r, 0, sizeof(r));
        r.type = CON_WINDOW_EVENT;
        r.raw[0] = (UINT32)cols | (UINT32)rows << 16;
        UmConsolePushInput(c, &r, 1);
    }
}

/* Under in_lock: append character @ch to @buf as UTF-8, keeping what does
 * not fit for the next read */
static int put_utf8(UmConsole *c, char *buf, int n, int cap, UINT32 ch)
{
    char t[4];
    int k = 0;
    if (ch < 0x80) t[k++] = (char)ch;
    else if (ch < 0x800) { t[k++] = (char)(0xC0 | ch >> 6); t[k++] = (char)(0x80 | (ch & 0x3F)); }
    else { t[k++] = (char)(0xE0 | ch >> 12); t[k++] = (char)(0x80 | ((ch >> 6) & 0x3F)); t[k++] = (char)(0x80 | (ch & 0x3F)); }
    for (int i = 0; i < k; i++) {
        if (n < cap) buf[n++] = t[i];
        else c->pend[c->pend_n++] = t[i];
    }
    return n;
}

/* Under in_lock: whether a line (up to Enter) is queued */
static bool line_ready(UmConsole *c)
{
    for (UINT32 i = c->in_tail; i != c->in_head; i++) {
        const UmConInput *r = &c->in[i % IN_RECS];
        if (is_key(r) && key_down(r) && r->key.ch == '\r') return true;
    }
    return false;
}

/* Under in_lock: whether a character is queued */
static bool char_ready(UmConsole *c)
{
    for (UINT32 i = c->in_tail; i != c->in_head; i++) {
        const UmConInput *r = &c->in[i % IN_RECS];
        if (is_key(r) && key_down(r) && r->key.ch) return true;
    }
    return false;
}

int um_console_read(UmConsole *c, char *buf, int cap, UmProcess *p)
{
    /* Line mode: wait for a complete line (or EOF); return at most that
     * line, with Enter as "\r\n".  Raw mode: wait for a character; return
     * the characters queued.  Records that are not characters (key
     * releases, arrows...) are dropped on the way, as on Windows. */
    if (!c) return 0;                                   /* no console: end of file */
    if (cap <= 0) return 0;
    for (;;) {
        UINT32 gen = waitq_gen(&c->in_waitq);
        IrqState s = spin_lock_irqsave(&c->in_lock);
        bool line = c->in_mode & CON_ENABLE_LINE_INPUT;
        int n = 0;
        while (c->pend_n && n < cap) {                  /* the rest of a character */
            buf[n++] = c->pend[0];
            memmove(c->pend, c->pend + 1, (size_t)--c->pend_n);
        }
        if (n || (line ? line_ready(c) : char_ready(c))) {
            while (c->in_tail != c->in_head && n < cap && !c->pend_n) {
                UmConInput *r = &c->in[c->in_tail % IN_RECS];
                c->in_tail++;
                if (!is_key(r) || !key_down(r) || !r->key.ch) continue;
                UINT32 ch = r->key.ch;
                if (ch >= 0xD800 && ch < 0xDC00) ch = '?';      /* (no surrogate pairs from keys) */
                if (ch == '\r' && line) {
                    n = put_utf8(c, buf, n, cap, '\r');
                    n = put_utf8(c, buf, n, cap, '\n');
                    break;
                }
                n = put_utf8(c, buf, n, cap, ch);
            }
            in_changed(c);
            spin_unlock_irqrestore(&c->in_lock, s);
            return n;
        }
        if (c->in_eof) {
            c->in_eof = false;
            in_changed(c);
            spin_unlock_irqrestore(&c->in_lock, s);
            return 0;
        }
        spin_unlock_irqrestore(&c->in_lock, s);
        if (p && um_stopping()) return -1;
        waitq_wait(&c->in_waitq, gen, sched_to_look());
    }
}

/* ReadConsoleInput / PeekConsoleInput: up to @max records into @out;
 * @wait: block until there is one */
int um_console_records(UmConsole *c, UmConInput *out, int max, bool remove, bool wait)
{
    if (!c) return 0;
    for (;;) {
        UINT32 gen = waitq_gen(&c->in_waitq);
        IrqState s = spin_lock_irqsave(&c->in_lock);
        int n = 0;
        for (UINT32 i = c->in_tail; i != c->in_head && n < max; i++) out[n++] = c->in[i % IN_RECS];
        if (n || !wait) {
            if (remove) { c->in_tail += (UINT32)n; in_changed(c); }
            spin_unlock_irqrestore(&c->in_lock, s);
            return n;
        }
        spin_unlock_irqrestore(&c->in_lock, s);
        if (um_stopping()) return -1;
        waitq_wait(&c->in_waitq, gen, sched_to_look());
    }
}

int um_console_count(UmConsole *c)
{
    if (!c) return 0;
    IrqState s = spin_lock_irqsave(&c->in_lock);
    int n = (int)(c->in_head - c->in_tail);
    spin_unlock_irqrestore(&c->in_lock, s);
    return n;
}

void um_console_flush(UmConsole *c)
{
    if (!c) return;
    IrqState s = spin_lock_irqsave(&c->in_lock);
    c->in_tail = c->in_head;
    c->pend_n = 0;
    in_changed(c);
    spin_unlock_irqrestore(&c->in_lock, s);
}

void um_console_set_mode(UmConsole *c, bool input, UINT32 mode)
{
    if (!c) return;
    if (input) { c->in_mode = mode; return; }
    um_lock(&c->out_lock);
    if ((c->out_mode ^ mode) & CON_NEWLINE_NO_RETURN) out_taken(c);   /* (what was written before: as it was) */
    c->out_mode = mode;
    um_unlock(&c->out_lock);
}

void um_console_size(UmConsole *c, int *cols, int *rows)
{
    *cols = c ? c->cols : 80;
    *rows = c ? c->rows : 25;
}

/* A screen buffer's handles are counted here; its cells are the host's */
UINT32 um_console_screen_create(UmConsole *c, UINT32 *id)
{
    if (!c || !id) return 0xC0000008u;
    IrqState s = spin_lock_irqsave(&c->screen_lock);
    int i = 0;
    while (i < CON_SCREENS && c->screen[i].id) i++;
    if (i < CON_SCREENS) {
        *id = c->screen[i].id = ++c->last_screen;
        c->screen[i].refs = 1;
    }
    spin_unlock_irqrestore(&c->screen_lock, s);
    if (i == CON_SCREENS) return 0xC000009Au;
    UINT32 none = 0, status = um_console_call(c, *id, CON_SCREEN_CREATE, 0, NULL, 0, &none);
    if (status) um_console_screen_unref(c, *id);
    return status;
}

static void screen_count(UmConsole *c, UINT32 id, int by)
{
    if (!c || !id) return;
    bool closed = false;
    IrqState s = spin_lock_irqsave(&c->screen_lock);
    for (int i = 0; i < CON_SCREENS; i++) {
        if (c->screen[i].id != id || c->screen[i].closed) continue;
        c->screen[i].refs += (UINT32)by;
        if (c->screen[i].refs) continue;
        if (hostless(c)) c->screen[i].id = 0;           /* (nobody to tell) */
        else closed = c->screen[i].closed = true;
    }
    spin_unlock_irqrestore(&c->screen_lock, s);
    if (closed) out_changed(c);
}

void um_console_screen_ref(UmConsole *c, UINT32 id)   { screen_count(c, id, 1); }
void um_console_screen_unref(UmConsole *c, UINT32 id) { screen_count(c, id, -1); }
