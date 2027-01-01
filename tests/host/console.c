/* The kernel's consoles (kernel/um/um_console.c) and the host that keeps
 * their screen buffers (userland/novacon: console_host.c here stands in for
 * its host.c), without a VM: whenever a program waits, the host has its turn. */
#include "../../kernel/ke/spinlock.h"
/* (interrupts are not ours to switch off here) */
#define spin_lock_irqsave(l)         (spin_lock(l), (IrqState)0)
#define spin_unlock_irqrestore(l, s) ((void)(s), spin_unlock(l))
#define ob_lock   kernel_ob_lock
#define ob_unlock kernel_ob_unlock
#include "../../kernel/um/um_internal.h"
#undef ob_lock
#undef ob_unlock
#define ob_lock()    0
#define ob_unlock(s) (void)(s)
#include "../../kernel/um/um_console.c"
#include <assert.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
extern int vsnprintf(char *, size_t, const char *, __builtin_va_list);
extern int puts(const char *);

/* console_host.c */
typedef struct { UINT32 (*next)(void *, UINT32, UINT32 *), (*answer)(void *, UINT32), (*mode)(void); bool (*rubout)(void); int (*key)(const void *, int); } Kernel;
void  host_start(const Kernel *k, int cols, int rows, bool crlf);
bool  host_turn(void);                       /* false: nothing waited */
void  host_resize(int cols, int rows);
void  host_keys(const char *s);
const char *host_output(void);               /* since the last time */
int   host_screens(void);
void  host_stop(void);

static UmConsole *con;
static UmObject out_ob;
static UmProcess fake;
static bool stopping, absent;
static int waits;

UmProcess *UmCurrent(void) { return &fake; }
bool um_stopping(void) { return stopping; }
void um_lock(UmLock *l) { l->depth++; }
void um_unlock(UmLock *l) { assert(l->depth-- > 0); }
KSpinLock g_um_oblock;
void smp_poll_tlb(void) {}
void um_ob_wake(UmObject *o) { o->signaled = true; }
void um_ob_wake_boost(UmObject *o, int boost) { (void)boost; o->signaled = true; }
UmObject *um_ob_ref(UmObject *o) { o->refs++; return o; }
void um_ob_unref(UmObject *o) { if (!--o->refs) free(o); }
uint64_t sched_to_look(void) { return 10; }
void waitq_wake(WaitQueue *q) { q->gen++; }
void waitq_wake_boost(WaitQueue *q, int boost, UINT32 tag) { (void)boost; (void)tag; q->gen++; }
void waitq_wait(WaitQueue *q, UINT32 gen, UINT64 ticks)
{
    (void)ticks;
    assert(q->gen == gen || !absent);
    waits++;
    assert(out_ob.signaled);                 /* (or the host would sleep on) */
    if (!absent) host_turn();
}
void *kmalloc(size_t n) { return malloc(n); }
void *kzalloc(size_t n) { return calloc(1, n); }
void kfree(void *p) { free(p); }
NTSTATUS CopyToUser(void *to, const void *from, size_t n) { memcpy(to, from, n); return 0; }
NTSTATUS CopyFromUser(void *to, const void *from, size_t n) { memcpy(to, from, n); return 0; }
void kprintf(const char *f, ...) { (void)f; }

static UINT32 k_next(void *b, UINT32 cap, UINT32 *need) { return um_console_serve(con, (UINT64)(uintptr_t)b, cap, need); }
static UINT32 k_answer(void *b, UINT32 n) { return um_console_answer(con, (UINT64)(uintptr_t)b, n); }
static UINT32 k_mode(void) { return UmConsoleInputMode(con); }
static bool k_rubout(void) { return um_console_rubout(con); }
static int k_key(const void *r, int n) { return UmConsolePushInput(con, r, n); }

typedef struct { UINT16 ch, attr; } Cell;
typedef struct { INT16 cols, rows, cursor_x, cursor_y; UINT16 attr; INT16 window[4], max[2]; } Info;
typedef struct { INT16 x, y, width, height, left, top, right, bottom, dest_x, dest_y; UINT32 count; UINT16 value, attributes; INT16 clip[4]; UINT32 flags; } Request;

static UINT32 r;
static UINT32 call(UINT32 screen, UINT32 op, void *data, UINT32 len) { return um_console_call(con, screen, op, 0, data, len, &r); }
static UINT32 cursor(UINT32 op, UINT32 value) { return um_console_call(con, 0, op, value, NULL, 0, &r); }
static void drain(void) { while (host_turn()) {} assert(!out_ob.signaled); }
static void say(const char *s) { assert(um_console_write(con, s, (int)strlen(s)) == (int)strlen(s)); }
static bool drawn(const char *s) { drain(); const char *o = host_output(); return !strcmp(o, s); }
static Info info(UINT32 screen) { Info i; assert(!call(screen, CON_SCREEN_INFO, &i, sizeof(i))); return i; }

static void start(bool crlf)
{
    static const Kernel k = { k_next, k_answer, k_mode, k_rubout, k_key };
    con = UmConsoleNew();
    assert(con);
    um_console_set_output_object(con, &out_ob);
    host_start(&k, 80, 25, crlf);
}

static void the_cursor(void)
{
    assert(um_console_call(NULL, 0, CON_SET_CURSOR, 0, NULL, 0, &r) == 0xC0000008u);
    assert(!cursor(CON_SET_CURSOR, 79 | 24 << 16) && drawn("\x1b[25;80H"));
    assert(cursor(CON_SET_CURSOR, 80) == 0xC000000Du);
    assert(cursor(CON_SET_CURSOR, 25 << 16) == 0xC000000Du);
    assert(cursor(CON_SET_CURSOR, 0xFFFF) == 0xC000000Du);
    assert(!cursor(CON_SET_CURSOR_INFO, 100) && drawn("\x1b[?25l"));
    assert(!cursor(CON_GET_CURSOR_INFO, 0) && r == 100);
    assert(cursor(CON_SET_CURSOR_INFO, 0) == 0xC000000Du);
    assert(cursor(CON_SET_CURSOR_INFO, 101) == 0xC000000Du);
    assert(cursor(CON_SET_CURSOR_INFO, 0x201) == 0xC000000Du);
    assert(!cursor(CON_SET_CURSOR_INFO, 1 | 0x100) && drawn("\x1b[?25h"));
    assert(!cursor(CON_GET_CURSOR_INFO, 0) && r == (1 | 0x100));
    Info i = info(0);
    assert(i.cols == 80 && i.rows == 25 && i.cursor_x == 79 && i.cursor_y == 24);
}

static void cells(void)
{
    struct { Request q; UINT16 out[4]; } line = { { .x = 2, .y = 3, .count = 3, .value = 'Q' } };
    assert(!call(0, CON_SCREEN_FILL_CHAR, &line.q, sizeof(line.q)) && r == 3);
    line.q.value = 0x1E;
    assert(!call(0, CON_SCREEN_FILL_ATTR, &line.q, sizeof(line.q)) && r == 3);
    assert(!call(0, CON_SCREEN_READ_TEXT, &line, sizeof(line)) && r == 3);
    assert(line.out[0] == 'Q' && line.out[1] == 'Q' && line.out[2] == 'Q');
    assert(!call(0, CON_SCREEN_READ_ATTR, &line, sizeof(line)) && r == 3);
    assert(line.out[0] == 0x1E && line.out[2] == 0x1E);
    Request at = { .x = 4, .y = 5 };
    assert(!call(0, CON_SCREEN_SET_CURSOR, &at, sizeof(at)));
    Info i = info(0);
    assert(i.cursor_x == 4 && i.cursor_y == 5);
    say("written at once");                              /* (a call sees what was written before it) */
    assert(info(0).cursor_x == 19);

    struct { Request q; Cell c[4]; } box = { { .width = 2, .height = 2, .left = 1, .top = 1, .right = 2, .bottom = 2 },
                                             { { 'A', 0x1F }, { 'B', 0x2E }, { 'C', 0x3D }, { 'D', 0x4C } } };
    assert(!call(0, CON_SCREEN_WRITE_CELLS, &box, sizeof(box)));
    memset(box.c, 0, sizeof(box.c));
    assert(!call(0, CON_SCREEN_READ_CELLS, &box, sizeof(box)));
    assert(box.c[0].ch == 'A' && box.c[3].ch == 'D' && box.c[1].attr == 0x2E);
    Request scroll = { .left = 1, .top = 1, .right = 2, .bottom = 2, .dest_x = 2, .dest_y = 2, .value = '.', .attributes = 7 };
    assert(!call(0, CON_SCREEN_SCROLL, &scroll, sizeof(scroll)));
    assert(!call(0, CON_SCREEN_READ_CELLS, &box, sizeof(box)));
    assert(box.c[0].ch == '.' && box.c[1].ch == '.' && box.c[2].ch == '.' && box.c[3].ch == 'A');

    /* a region wider and higher than the screen: cut to it, and the program is told */
    static struct { Request q; Cell c[100 * 40]; } big = { { .width = 100, .height = 40, .right = 99, .bottom = 39 } };
    for (int k = 0; k < 100 * 40; k++) big.c[k] = (Cell){ 'z', 7 };
    assert(!call(0, CON_SCREEN_WRITE_CELLS, &big, sizeof(big)) && big.q.right == 79 && big.q.bottom == 24);
    drain();
    host_output();
}

static void screens(void)
{
    UINT32 second, extra[CON_SCREENS];
    assert(!um_console_screen_create(con, &second) && second);
    Request size = { .width = 2, .height = 2 };
    assert(!call(second, CON_SCREEN_SET_SIZE, &size, sizeof(size)));
    struct { Request q; Cell c[4]; } box = { { .width = 2, .height = 2, .right = 1, .bottom = 1 } };
    for (int i = 0; i < 4; i++) box.c[i] = (Cell){ (UINT16)('W' + i), 0x1F };
    assert(!call(second, CON_SCREEN_WRITE_CELLS, &box, sizeof(box)) && drawn(""));     /* (not the one shown) */
    assert(um_console_write_screen(con, second, "\x1b[H\x1b[mhi", 8) == 8);
    assert(um_console_write_screen(con, 0, "one", 3) == 3 && drawn("one"));
    assert(!call(second, CON_SCREEN_ACTIVATE, NULL, 0));
    drain();
    assert(!strncmp(host_output(), "\x1b[2J\x1b[H\x1b[1;1H", 13));
    assert(host_screens() == 2);
    um_console_screen_ref(con, second);
    um_console_screen_unref(con, second);
    um_console_screen_unref(con, second);                /* closed, and still the one shown */
    drain();
    assert(host_screens() == 2);
    assert(call(second, CON_SCREEN_INFO, &box, sizeof(box)) == 0);
    assert(!call(0, CON_SCREEN_ACTIVATE, NULL, 0) && host_screens() == 1);
    for (int i = 0; i < CON_SCREENS; i++) assert(!um_console_screen_create(con, &extra[i]));
    assert(um_console_screen_create(con, &second) == 0xC000009Au);
    for (int i = 0; i < CON_SCREENS; i++) um_console_screen_unref(con, extra[i]);
    drain();
    assert(host_screens() == 1);
    host_output();
}

static void more_than_fits(void)
{
    static char text[3 * OUT_SIZE + 1];
    for (UINT32 i = 0; i < sizeof(text) - 1; i++) text[i] = (char)('a' + i % 26);
    waits = 0;
    say(text);
    assert(waits >= 2);
    drain();
    const char *o = host_output();
    assert(!strcmp(o, text));
    stopping = absent = true;                            /* the program is ended while it waits */
    assert(um_console_write(con, text, (int)sizeof(text) - 1) == OUT_SIZE);
    assert(cursor(CON_SET_CURSOR_INFO, 25 | 0x100) == 0xC0000120u);
    stopping = absent = false;
    assert(!cursor(CON_GET_CURSOR_INFO, 0) && r == (1 | 0x100));   /* (the one given up is not drawn) */
    drain();
    host_output();
}

static void line_feeds(void)
{
    say("a\nb\r\nc");
    um_console_set_mode(con, false, CON_OUT_DEFAULT | CON_NEWLINE_NO_RETURN);
    say("d\ne");
    um_console_set_mode(con, false, CON_OUT_DEFAULT);
    say("\n");
    assert(drawn("a\r\nb\r\ncd\ne\r\n"));
}

static int line(char *buf, int cap) { int n = um_console_read(con, buf, cap, NULL); buf[n] = 0; return n; }

static void keys(void)
{
    char b[64];
    host_keys("dix\x7Fr\r");
    assert(drawn("dix\b \br\r\n") && line(b, 63) == 5 && !strcmp(b, "dir\r\n"));
    host_keys("no\x03");
    assert(drawn("no\b \b\b \b^C\r\n") && line(b, 63) == 2);
    host_keys("\xC3\xA9\r");
    assert(line(b, 63) == 4 && !strcmp(b, "\xC3\xA9\r\n"));
    drain();
    host_output();
    um_console_flush(con);
    um_console_set_mode(con, true, CON_ENABLE_PROCESSED_INPUT);
    host_keys("x\x1b[1;5C\x1bOP\x1b");
    UmConInput in[16];
    assert(um_console_records(con, in, 16, true, false) == 8 && drawn(""));
    assert(in[0].key.ch == 'x' && in[0].key.down && !in[1].key.down);
    assert(in[2].key.vk == 0x27 && in[2].key.ctrl == (CON_LEFT_CTRL | 0x100) && !in[2].key.ch);
    assert(in[4].key.vk == 0x70 && in[6].key.vk == 0x1B && in[6].key.ch == 0x1B);
    um_console_set_mode(con, true, CON_IN_DEFAULT);
}

static void sizes(void)
{
    say("\x1b[H\x1b[2Jtop");
    drain();
    host_output();
    UmConsoleSetSize(con, 100, 30);
    host_resize(100, 30);
    Info i = info(0);
    assert(i.cols == 100 && i.rows == 30 && i.cursor_x == 3);
    drain();
    assert(strstr(host_output(), "top"));
}

static void nobody(void)
{
    host_stop();
    um_console_set_output_object(con, NULL);
    absent = true;
    say("unseen");
    Info i = info(0);
    assert(i.cols == 100 && i.rows == 30 && i.window[2] == 99);
    assert(!cursor(CON_SET_CURSOR, 1) && !cursor(CON_GET_CURSOR_INFO, 0) && r == (25 | 0x100));
    struct { Request q; UINT16 out[4]; } line = { { .count = 3 } };
    assert(!call(0, CON_SCREEN_FILL_CHAR, &line.q, sizeof(line.q)));
    assert(call(0, CON_SCREEN_READ_TEXT, &line, sizeof(line)) == 0xC0000008u);
    for (int k = 0; k < 20; k++) { UINT32 s; assert(!um_console_screen_create(con, &s)); um_console_screen_unref(con, s); }
    UmConsoleRelease(con);
    absent = false;
}

static void closed(void)
{
    start(false);
    say("last words\n");
    um_console_end_output(con);
    absent = true;
    say("too late");
    while (host_turn()) {}
    assert(!strcmp(host_output(), "last words\n") && out_ob.signaled);      /* (the end stays signaled) */
    host_stop();
    um_console_set_output_object(con, NULL);
    UmConsoleRelease(con);
}

int main(void)
{
    start(true);
    the_cursor();
    cells();
    screens();
    more_than_fits();
    line_feeds();
    keys();
    sizes();
    nobody();
    closed();
    puts("consoles: cursor, cells, screen buffers, backpressure, line feeds, keys, sizes and no host passed");
    return 0;
}
