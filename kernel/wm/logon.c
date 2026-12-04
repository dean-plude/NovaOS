/* Trusted logon state and protected desktop transitions.
 * The visible sign-in and lock UI runs in the kernel-launched Ring 3
 * nova_shell.exe --secure-logon process. This file owns only account and
 * session transitions; it has no painter or password-entry buffer.
 */
#include "logon.h"
#include "wm.h"
#include "consent.h"
#include "../um/um_scanout_turn.h"
#include "../um/um.h"
#include "../ke/printf.h"
#include "../lib/string.h"

enum { MODE_OFF, MODE_BOOT, MODE_LOCK };

static volatile int g_mode;
static volatile bool g_lock_req;
static UINT32 g_switch_req;
static bool g_switch_pending;
static UINT64 g_user_switch;
static bool g_first_done;
static volatile UINT32 g_signout_req;
static volatile UINT32 g_secure_complete_req;

static bool selectable_account(UINT32 rid, UmAccount *out)
{
    if (rid) return um_account_get(rid, out) && !(out->flags & UM_ACCT_DISABLED);
    static UmAccount all[32];
    int n = um_accounts_list(all, 32);
    for (int i = 0; i < n; ++i) {
        if (all[i].flags & UM_ACCT_DISABLED) continue;
        if (out) *out = all[i];
        return true;
    }
    return false;
}

static void show_for(int mode, UINT32 pick)
{
    UmAccount account;
    if (!selectable_account(pick, &account)) {
        g_mode = MODE_OFF;
        return;
    }
    g_mode = mode;
    kprintf("[LOGON] %s screen requested for %s\n", mode == MODE_LOCK ? "Lock" : "Sign-in", account.name);
    WmInvalidateBackground();
    WmInvalidate();
}

static void show(int mode) { show_for(mode, 0); }

bool LogonStart(void)
{
    if (!um_account_signin_required()) {
        um_session_set(um_session_rid());
        WmSetSession(um_session_rid());
        g_first_done = true;
        return true;
    }
    show(MODE_BOOT);
    if (g_mode == MODE_OFF) { g_first_done = true; return true; }
    return false;
}

bool LogonTakeFirstSignIn(void)
{
    static bool taken;
    if (!g_first_done || taken) return false;
    taken = true;
    return true;
}

bool LogonActive(void) { return g_mode != MODE_OFF; }
void LogonLock(void) { __atomic_store_n(&g_lock_req, true, __ATOMIC_RELEASE); }

void LogonSwitchTo(UINT32 rid)
{
    if (g_mode != MODE_OFF) return;
    if (UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED)) show_for(MODE_BOOT, rid);
    else {
        g_switch_req = rid;
        g_switch_pending = true;
    }
}

void LogonRequestSwitchTo(UINT32 session, UINT32 rid)
{
    __atomic_store_n(&g_user_switch, ((UINT64)session << 32) | rid, __ATOMIC_RELEASE);
}

void LogonSignOut(UINT32 rid) { __atomic_store_n(&g_signout_req, rid, __ATOMIC_RELEASE); }

bool LogonCompleteSecure(UINT32 rid)
{
    UmAccount account;
    if (g_mode == MODE_OFF || !selectable_account(rid, &account)) return false;
    __atomic_store_n(&g_secure_complete_req, rid, __ATOMIC_RELEASE);
    return true;
}

static void complete_secure(UINT32 rid)
{
    UmAccount account;
    if (g_mode == MODE_OFF || !selectable_account(rid, &account)) return;
    UINT32 was = um_session_rid();
    if (!(g_mode == MODE_LOCK && rid == was && um_session_signed_in(was))) {
        um_session_set(rid);
        WmSetSession(rid);
    }
    if (g_mode == MODE_BOOT) g_first_done = true;
    g_mode = MODE_OFF;
    WmInvalidateBackground();
    WmInvalidate();
    kprintf("[LOGON] %s authenticated by the protected Ring 3 shell\n", account.name);
}

static void sign_out(UINT32 rid)
{
    UmAccount account;
    if (!um_session_signed_in(rid) || !um_account_get(rid, &account)) return;
    int n = UmEndSession(rid);
    WmCloseSession(rid);
    um_session_end(rid);
    kprintf("[LOGON] %s signed out (%d programs ended)\n", account.name, n);
    if (rid == um_session_rid() && g_mode == MODE_OFF) show(MODE_BOOT);
    WmInvalidate();
}

void LogonPoll(void)
{
    if (!__atomic_load_n(&g_signout_req, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&g_secure_complete_req, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&g_lock_req, __ATOMIC_ACQUIRE) && !g_switch_pending &&
        !__atomic_load_n(&g_user_switch, __ATOMIC_ACQUIRE)) return;
    if (!UmScanoutQuiesce(UM_SCANOUT_TRANSITION_PROTECTED)) return;
    UINT32 out = __atomic_exchange_n(&g_signout_req, 0, __ATOMIC_ACQ_REL);
    if (out) sign_out(out);
    if (__atomic_exchange_n(&g_lock_req, false, __ATOMIC_ACQ_REL) && g_mode == MODE_OFF)
        show(MODE_LOCK);
    if (g_switch_pending) {
        g_switch_pending = false;
        if (g_mode == MODE_OFF) show_for(MODE_BOOT, g_switch_req);
    }
    UINT64 request = __atomic_exchange_n(&g_user_switch, 0, __ATOMIC_ACQ_REL);
    UINT32 caller = (UINT32)(request >> 32), target = (UINT32)request;
    UmAccount account;
    if (caller && g_mode == MODE_OFF && !ConsentActive() &&
        caller == um_session_rid() && um_session_signed_in(caller) &&
        selectable_account(target, &account))
        show_for(MODE_BOOT, target);
    UINT32 secure = __atomic_exchange_n(&g_secure_complete_req, 0, __ATOMIC_ACQ_REL);
    if (secure) complete_secure(secure);
}
