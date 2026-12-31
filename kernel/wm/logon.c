/*
 * logon.c — the sign-in and lock screen and UAC's prompt (see logon.h)
 *
 * The desktop loop owns all of this (LogonPoll).  Other threads leave
 * requests: to lock, to sign out, a program that wants to run as
 * administrator (one at a time: g_busy), and logonui.exe's answers
 * (g_try).  What logonui.exe is to show is written down in g_view, which
 * its waiting call copies.
 *
 * Signing in as another account while one is signed in switches
 * (WmSetSession): the first one's windows are put away with their programs
 * still running, and come back when it signs in again.  Sign-out ends an
 * account's programs (UmEndSession) and closes its windows.  A wrong
 * password is not followed by another try for a second.
 */

#include "logon.h"
#include "desktop.h"
#include "wm.h"
#include "../ke/printf.h"
#include "../ke/probe.h"
#include "../ke/scheduler.h"
#include "../ke/smp.h"
#include "../ke/spinlock.h"
#include "../ke/waitq.h"
#include "../lib/string.h"
#include "../um/um_internal.h"
#include "../../userland/include/novalogon.h"

#define ST_LOGON_FAILURE 0xC000006Du
#define NO_UI_TICKS      (20 * 100)        /* a prompt nobody can show is a No after this long */

/* The sign-in or lock screen: LOGON_NONE, LOGON_BOOT or LOGON_LOCK */
static UINT32 g_mode, g_pick;
static bool   g_first_done;
static volatile bool   g_lock_req;
static volatile UINT32 g_signout_req;      /* an account to sign out (LogonSignOut) */

/* The program that asks to run as administrator */
static volatile UINT32 g_busy;
static volatile UINT32 g_pending;          /* waiting for the desktop to show it */
static volatile UINT32 g_give_up;          /* the asker waits no longer */
static volatile UINT32 g_done;             /* answered: g_answer */
static UINT32 g_answer, g_self;
static bool   g_cred, g_on;
static char   g_path[160], g_name[64];

/* The password lsass is looking at */
static UmCheck g_check;
static UINT32  g_checking;                 /* the screen it was typed on (g_serial); 0 none */
static UINT32  g_status, g_tries;
static UINT64  g_retry_at;

/* The screen while the machine goes (LOGON_RESTARTING ...), and whether it is up */
static UINT32 g_leave;
static volatile bool g_leave_shown;

/* What logonui.exe is to show, and what it answered */
static UINT32    g_serial, g_screen;       /* the screen that is up, and its number */
static UINT32    g_prompts;                /* programs that asked so far */
static bool      g_changed = true;
static KSpinLock g_view_lock = KSPINLOCK_INIT;
static WaitQueue g_view_waitq = WAITQ_INIT;
static NovaLogon g_view;
enum { TRY_NONE, TRY_COMING, TRY_READY };
static volatile int g_try_state;
static NovaLogon g_try;

static void wipe(void *p, size_t n)
{
    volatile UINT8 *b = p;
    while (n--) *b++ = 0;
}

static bool take(volatile UINT32 *flag) { return __atomic_exchange_n(flag, 0, __ATOMIC_ACQ_REL) != 0; }

/* -----------------------------------------------------------------------
 * What is shown
 * ----------------------------------------------------------------------- */
/* Every account that may sign in.  Locked, the others are there too: one of
 * them may switch in while the one that locked it stays signed in, as on
 * Windows. */
static UINT32 list_accounts(LogonAccount *out)
{
    static UmAccount all[32];                                      /* (the desktop thread's) */
    int n = um_accounts_list(all, 32);
    UINT32 k = 0;
    for (int i = 0; i < n && k < LOGON_ACCOUNTS; i++) {
        if (all[i].flags & UM_ACCT_DISABLED) continue;
        LogonAccount *a = &out[k++];
        a->rid = all[i].rid;
        a->password = all[i].password;
        a->signed_in = um_session_signed_in(all[i].rid);
        ksnprintf(a->name, sizeof(a->name), "%s", all[i].name);
        ksnprintf(a->full, sizeof(a->full), "%s", all[i].full);
        um_account_picture(all[i].rid, a->picture, sizeof(a->picture));
    }
    return k;
}

/* Tell the window manager and logonui.exe what is wanted now */
static void publish(void)
{
    static NovaLogon v;
    static UINT32 prompt;
    UINT32 screen = g_leave ? g_leave : g_mode ? g_mode : !g_on ? LOGON_NONE : g_cred ? LOGON_CREDENTIALS : LOGON_CONSENT;
    if (!g_changed) return;
    g_changed = false;
    if (screen != g_screen || (g_on && prompt != g_prompts)) {
        g_screen = screen;
        prompt = g_prompts;
        g_serial++;
        g_status = 0;
    }
    memset(&v, 0, sizeof(v));
    v.screen = screen;
    v.serial = g_serial;
    v.checking = g_checking && g_checking == g_serial;
    v.status = g_status;
    v.tries = g_tries;
    v.me = um_session_rid();
    v.rid = g_pick ? g_pick : v.me;
    if (g_mode && !g_leave) v.accounts = list_accounts(v.account);
    if (g_on) ksnprintf(v.path, sizeof(v.path), "%s", g_path);
    IrqState s = spin_lock_irqsave(&g_view_lock);
    v.seq = g_view.seq + 1;
    g_view = v;
    spin_unlock_irqrestore(&g_view_lock, s);
    waitq_wake(&g_view_waitq);
    WmSetSecure(g_mode || g_leave ? WM_SECURE_HIDE : g_on ? WM_SECURE_DIM : WM_SECURE_OFF, g_serial);
}

bool   LogonActive(void) { return g_mode != LOGON_NONE; }
UINT32 LogonSerial(void) { return g_serial; }

/* -----------------------------------------------------------------------
 * The sign-in screen
 * ----------------------------------------------------------------------- */
static void show_for(UINT32 mode, UINT32 pick)
{
    static LogonAccount any[LOGON_ACCOUNTS];
    if (!list_accounts(any)) return;                               /* (nothing to sign in as) */
    g_mode = mode;
    g_pick = pick;
    g_changed = true;
}

bool LogonStart(void)
{
    if (um_account_signin_required()) show_for(LOGON_BOOT, 0);
    else {
        um_session_set(um_session_rid());
        WmSetSession(um_session_rid());
    }
    if (g_mode) { publish(); return false; }
    g_first_done = true;
    return true;
}

bool LogonTakeFirstSignIn(void)
{
    static bool taken;
    if (!g_first_done || taken) return false;
    taken = true;
    return true;
}

void LogonLock(void) { __atomic_store_n(&g_lock_req, true, __ATOMIC_RELEASE); }

void LogonSwitchTo(UINT32 rid)
{
    if (!g_mode) show_for(LOGON_BOOT, rid);
}

void LogonSignOut(UINT32 rid) { __atomic_store_n(&g_signout_req, rid, __ATOMIC_RELEASE); }

/* Sign-out: the account's programs are ended and its windows closed;
 * the sign-in screen follows when it was the one on the screen */
static void sign_out(UINT32 rid)
{
    UmAccount a;
    if (!um_session_signed_in(rid) || !um_account_get(rid, &a)) return;
    int n = UmEndSession(rid);
    WmCloseSession(rid);
    um_session_end(rid);
    kprintf("[LOGON] %s signed out (%d programs ended)\n", a.name, n);
    if (rid == um_session_rid() && !g_mode) show_for(LOGON_BOOT, 0);
    g_changed = true;
    WmInvalidate();
}

static void sign_in(UINT32 rid)
{
    UmAccount a, o;
    UINT32 was = um_session_rid();
    if (!um_account_get(rid, &a)) return;
    if (g_mode == LOGON_LOCK && rid == was && um_session_signed_in(was)) kprintf("[LOGON] %s unlocked the screen\n", a.name);
    else {
        bool other = g_first_done && rid != was && um_session_signed_in(was);
        um_session_set(rid);
        WmSetSession(rid);
        if (other) kprintf("[LOGON] Switched to %s (%s stays signed in)\n", a.name, um_account_get(was, &o) ? o.name : "?");
    }
    if (g_mode == LOGON_BOOT) g_first_done = true;
    g_mode = LOGON_NONE;
    g_pick = 0;
    g_changed = true;
    WmInvalidateBackground();
    WmInvalidate();
}

/* -----------------------------------------------------------------------
 * UAC's prompt
 * ----------------------------------------------------------------------- */
UINT32 ConsentAsk(const char *path, bool credentials, UINT32 self)
{
    if (!DesktopAvailable()) {
        kprintf("[UAC] No desktop to ask on: %s does not run as administrator\n", path);
        return 0;
    }
    while (__atomic_exchange_n(&g_busy, 1u, __ATOMIC_ACQUIRE)) sched_sleep_tick();
    ksnprintf(g_path, sizeof(g_path), "%s", path);
    const char *base = g_path;
    for (const char *c = g_path; *c; c++) if (*c == '\\' || *c == '/') base = c + 1;
    ksnprintf(g_name, sizeof(g_name), "%s", base);
    g_cred = credentials;
    g_self = self;
    g_answer = 0;
    __atomic_store_n(&g_done, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_pending, 1u, __ATOMIC_RELEASE);
    UINT32 depth = bkl_drop();                 /* (the desktop needs it) */
    UINT64 seen = sched_ticks();               /* logonui.exe, which is to show it, running */
    while (!__atomic_load_n(&g_done, __ATOMIC_ACQUIRE)) {
        sched_sleep_until(&g_done, sched_ticks() + 10);
        if (UmSystemRunning(UM_LOGONUI)) seen = sched_ticks();
        else if (sched_ticks() - seen > NO_UI_TICKS) __atomic_store_n(&g_give_up, 1u, __ATOMIC_RELEASE);
    }
    bkl_restore(depth);
    UINT32 a = g_answer;
    __atomic_store_n(&g_busy, 0u, __ATOMIC_RELEASE);
    return a;
}

static void answer(UINT32 rid)
{
    g_on = false;
    g_answer = rid;
    kprintf("[UAC] %s: %s\n", g_name, rid ? "allowed" : "refused");
    __atomic_store_n(&g_done, 1u, __ATOMIC_RELEASE);
    g_changed = true;
    WmInvalidate();
}

/* -----------------------------------------------------------------------
 * Answers
 * ----------------------------------------------------------------------- */
void LogonLeave(UINT32 screen)
{
    g_leave = screen;
    g_leave_shown = false;
    g_changed = true;
}

bool LogonLeaveShown(void) { return g_leave_shown; }

/* What logonui.exe says the user did */
static void tried(const NovaLogon *q)
{
    if (g_leave) {
        if (q->op == LOGON_SHOWN && q->serial == g_serial && g_screen == g_leave) g_leave_shown = true;
        return;
    }
    if (q->serial != g_serial || g_checking || sched_ticks() < g_retry_at) return;
    bool start = false;
    if (q->op == LOGON_SIGN_IN && g_mode) {
        UmAccount a;
        if (!um_account_get(q->rid, &a) || (a.flags & UM_ACCT_DISABLED)) return;
        if (!a.password && a.profile[0]) { sign_in(a.rid); return; }
        start = um_check_start(&g_check, LSA_SIGN_IN, a.rid, "", q->password);
    } else if (q->op == LOGON_ANSWER && g_on && !g_mode) {
        if (!q->yes || !g_cred) { answer(q->yes ? g_self : 0); return; }
        start = um_check_start(&g_check, LSA_LOGON, 0, q->name, q->password);
    }
    if (!start) return;
    g_checking = g_serial;
    g_status = 0;
    g_changed = true;
}

/* lsass's answer, once it is there */
static void checked(void)
{
    UINT32 rid, st;
    if (!um_check_done(&g_check, &rid, &st)) return;
    bool mine = g_checking == g_serial && g_screen;                /* (else: that screen has gone meanwhile) */
    g_checking = 0;
    g_changed = true;
    if (!mine) return;
    UmAccount a;
    bool known = um_account_get(rid, &a);
    if (g_mode) {
        if (!st) { sign_in(rid); return; }
        if (st == ST_LOGON_FAILURE) kprintf("[LOGON] Wrong password for %s\n", known ? a.name : "?");
        else kprintf("[LOGON] %s cannot sign in: 0x%08x\n", known ? a.name : "?", st);
    } else {
        if (!st && known && (a.flags & UM_ACCT_ADMIN) && !(a.flags & UM_ACCT_DISABLED)) {
            kprintf("[UAC] %s approved %s\n", a.name, g_name);
            answer(rid);
            return;
        }
        if (!st) st = ST_LOGON_FAILURE;                            /* (not an administrator: the same words) */
        if (st == ST_LOGON_FAILURE) kprintf("[UAC] Wrong administrator name or password for %s\n", g_name);
    }
    if (st == ST_LOGON_FAILURE) g_retry_at = sched_ticks() + 100;
    g_status = st;
    g_tries++;
}

void LogonPoll(void)
{
    if (__atomic_load_n(&g_try_state, __ATOMIC_ACQUIRE) == TRY_READY) {
        tried(&g_try);
        wipe(&g_try, sizeof(g_try));
        __atomic_store_n(&g_try_state, TRY_NONE, __ATOMIC_RELEASE);
    }
    if (g_checking) checked();
    UINT32 out = __atomic_exchange_n(&g_signout_req, 0, __ATOMIC_ACQ_REL);
    if (out) sign_out(out);
    if (__atomic_exchange_n(&g_lock_req, false, __ATOMIC_ACQ_REL) && !g_mode) show_for(LOGON_LOCK, 0);
    if (take(&g_give_up)) {
        kprintf("[UAC] Nothing shows the prompt\n");
        take(&g_pending);
        answer(0);
    }
    if (!g_on && !g_mode && take(&g_pending)) {
        g_on = g_changed = true;
        g_prompts++;
    }
    publish();
}

UINT64 LogonCtl(UINT64 ptr)
{
    static NovaLogon mine;                      /* (its waiting thread's) */
    UINT32 head[2];
    if (!um_is_system(UM_LOGONUI)) return 0;
    if (!NT_SUCCESS(CopyFromUser(head, (const void *)(uintptr_t)ptr, sizeof(head)))) return 0;
    if (head[0] == LOGON_WAIT) {
        static volatile int waiting;
        if (__atomic_exchange_n(&waiting, 1, __ATOMIC_ACQUIRE)) return 0;
        bool news = false;
        while (!news && !um_stopping()) {
            UINT32 gen = waitq_gen(&g_view_waitq);
            IrqState s = spin_lock_irqsave(&g_view_lock);
            news = g_view.seq != head[1];
            if (news) mine = g_view;
            spin_unlock_irqrestore(&g_view_lock, s);
            if (!news) waitq_wait(&g_view_waitq, gen, 100);
        }
        bool ok = news && NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, &mine, sizeof(mine)));
        __atomic_store_n(&waiting, 0, __ATOMIC_RELEASE);
        return ok;
    }
    int none = TRY_NONE;
    while (!__atomic_compare_exchange_n(&g_try_state, &none, TRY_COMING, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
        if (um_stopping()) return 0;            /* (the desktop has not taken the last one yet) */
        none = TRY_NONE;
        sched_sleep_tick();
    }
    bool ok = NT_SUCCESS(CopyFromUser(&g_try, (const void *)(uintptr_t)ptr, sizeof(g_try)));
    g_try.name[LOGON_NAME_MAX] = g_try.password[LOGON_PASSWORD_MAX] = 0;
    __atomic_store_n(&g_try_state, ok ? TRY_READY : TRY_NONE, __ATOMIC_RELEASE);
    return ok;
}
