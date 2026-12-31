/*
 * um_accounts.c — local user accounts (the SAM) and the interactive
 * session
 *
 * Accounts live where Windows keeps them, in the registry under
 * HKLM\SAM\SAM\Domains\Account\Users\<RID as 8 hex digits> (no program but
 * lsass may open that key: um_registry.c refuses it):
 *
 *   Name          REG_SZ     the sign-in name (1-20 characters)
 *   FullName      REG_SZ     what the sign-in screen shows (may be empty)
 *   Flags         REG_DWORD  UM_ACCT_ADMIN, UM_ACCT_DISABLED
 *   Hash          REG_BINARY the password, hashed (none: it has no password)
 *
 * and HKLM\SAM\SAM\Domains\Account NextRid.  A user's SID is the machine
 * domain's, S-1-5-21-1000-2000-3000, and the RID: the first account (the
 * one Setup's first-boot screens name, welcome.exe) is 1001, as on
 * Windows, and every NovaOS before accounts ran as it.
 *
 * The kernel reads accounts, for the tokens it makes and the sign-in
 * screen.  Passwords, changes to accounts and their profiles are lsass's
 * (userland/programs/lsass.c), which it asks (novalsa.h).
 *
 * The interactive session is the account signed in on the screen
 * (wm/logon.c): programs the desktop starts get its token
 * (um_security.c).  The last one signed in is kept in
 * HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\LogonUI
 * LastLoggedOnUserSID and signs in again at the next start, unless it has
 * a password or there are other accounts to choose from: then the
 * sign-in screen comes first, as on Windows.
 *
 * Programs reach all of this through NtNovaAccount, which looks at who
 * asks and passes on what is lsass's (advapi32's LogonUser,
 * netapi32's NetUser*, userenv's profiles, user32's LockWorkStation).
 */

#include "um_internal.h"
#include "../ke/printf.h"
#include "../ke/probe.h"
#include "../ke/scheduler.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../fs/ramfs.h"
#include "um_ask.h"
#include "../wm/logon.h"

#define ST_SUCCESS              0x00000000u
#define ST_INVALID_PARAMETER    0xC000000Du
#define ST_NO_MEMORY            0xC0000017u
#define ST_BUFFER_TOO_SMALL     0xC0000023u
#define ST_ACCESS_DENIED        0xC0000022u
#define ST_ACCESS_VIOLATION     0xC0000005u
#define ST_INVALID_ACCOUNT_NAME 0xC0000062u
#define ST_USER_EXISTS          0xC0000063u
#define ST_NO_SUCH_USER         0xC0000064u
#define ST_LAST_ADMIN           0xC0000069u
#define ST_WRONG_PASSWORD       0xC000006Au
#define ST_PASSWORD_RESTRICTION 0xC000006Cu
#define ST_LOGON_FAILURE        0xC000006Du
#define ST_ACCOUNT_DISABLED     0xC0000072u
#define ST_NO_LOGON_SERVERS     0xC000005Eu
#define ST_TOO_MANY_HANDLES     0xC000011Fu
#define ST_INVALID_INFO_CLASS   0xC0000003u

#define SAM_KEY      "Machine\\SAM\\SAM\\Domains\\Account"
#define USERS_KEY    SAM_KEY "\\Users"
#define PROFILE_LIST "Machine\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList"
#define LOGONUI_KEY  "Machine\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Authentication\\LogonUI"
#define FIRST_RID    1001
#define MAX_ACCOUNTS 32

static UmLock g_lock;                      /* the first account made, and the accounts signed in */
static volatile UINT32 g_session_rid;      /* 0: not read yet */
/* The accounts signed in (fast user switching: one on the screen, the
 * others switched away from with their programs still running), in the
 * order they signed in; g_lock */
#define MAX_SESSIONS 8
static UINT32 g_signed[MAX_SESSIONS];
static int g_nsigned;
#define PICTURE_KEY "Machine\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users"

static void users_key(UINT32 rid, char *out, int cap) { ksnprintf(out, (size_t)cap, USERS_KEY "\\%08X", rid); }

void um_account_sid_string(UINT32 rid, char *out, int cap)
{
    ksnprintf(out, (size_t)cap, "S-1-5-21-1000-2000-3000-%u", rid);
}

void um_account_sid(UINT32 rid, UINT8 sid[28])
{
    static const UINT8 prefix[] = { 1, 5, 0, 0, 0, 0, 0, 5, 21, 0, 0, 0, 0xE8, 3, 0, 0, 0xD0, 7, 0, 0, 0xB8, 0x0B, 0, 0 };
    memcpy(sid, prefix, sizeof(prefix));
    memcpy(sid + 24, &rid, 4);
}

/* The RID of a local account's SID, else 0 */
UINT32 um_account_rid_of_sid(const UINT8 *sid)
{
    UINT8 mine[28];
    um_account_sid(0, mine);
    if (sid[1] != 5 || memcmp(sid, mine, 24)) return 0;
    UINT32 rid;
    memcpy(&rid, sid + 24, 4);
    return rid >= 1000 ? rid : 0;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool ieq(const char *a, const char *b)
{
    for (; *a && lower(*a) == lower(*b); a++, b++) {}
    return !*a && !*b;
}

/* The name the first-boot screens gave (um.c's USERNAME before accounts) */
static void setup_name(char *out, int cap)
{
    if (!um_registry_get_sz(UM_SETUP_KEY, "UserName", out, cap) || !out[0])
        ksnprintf(out, (size_t)cap, "dean");
}

/* The first account, made from what NovaOS had before accounts */
static void ensure_first(void)
{
    char k[96];
    users_key(FIRST_RID, k, sizeof(k));
    if (um_registry_key_exists(k)) return;
    char name[UM_ACCOUNT_NAME_MAX + 1];
    setup_name(name, sizeof(name));
    um_registry_set_sz(k, "Name", name);
    um_registry_set_sz(k, "FullName", "");
    um_registry_set_dword(k, "Flags", UM_ACCT_ADMIN);
    UINT32 next;
    if (!um_registry_get_dword(SAM_KEY, "NextRid", &next) || next <= FIRST_RID)
        um_registry_set_dword(SAM_KEY, "NextRid", FIRST_RID + 1);
    char sid[48], pk[160];
    um_account_sid_string(FIRST_RID, sid, sizeof(sid));
    ksnprintf(pk, sizeof(pk), PROFILE_LIST "\\%s", sid);
    um_registry_set_sz(pk, "ProfileImagePath", "C:\\");
    kprintf("[ACCT] First account %s (%s)\n", name, sid);
}

static bool read_account(UINT32 rid, UmAccount *a)
{
    char k[96];
    users_key(rid, k, sizeof(k));
    memset(a, 0, sizeof(*a));
    if (!um_registry_get_sz(k, "Name", a->name, sizeof(a->name)) || !a->name[0]) return false;
    a->rid = rid;
    um_registry_get_sz(k, "FullName", a->full, sizeof(a->full));
    um_registry_get_dword(k, "Flags", &a->flags);
    UINT8 h[64];
    a->password = um_registry_get_bin(k, "Hash", h, sizeof(h)) >= 0;
    char sid[48], pk[160];
    um_account_sid_string(rid, sid, sizeof(sid));
    ksnprintf(pk, sizeof(pk), PROFILE_LIST "\\%s", sid);
    if (!um_registry_get_sz(pk, "ProfileImagePath", a->profile, sizeof(a->profile))) a->profile[0] = 0;
    return true;
}

/* -----------------------------------------------------------------------
 * Lookups
 * ----------------------------------------------------------------------- */
static int list_locked(UmAccount *out, int cap)
{
    ensure_first();
    int n = 0;
    UINT16 w[64];
    for (UINT32 i = 0; n < cap; i++) {
        int len = um_registry_enum_key(USERS_KEY, i, w, 63, NULL);
        if (len < 0) break;
        UINT32 rid = 0;
        bool hex = len == 8;
        for (int j = 0; hex && j < len; j++) {
            UINT16 c = w[j];
            int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) hex = false;
            rid = rid << 4 | (UINT32)(d & 15);
        }
        if (!hex || !read_account(rid, &out[n])) continue;
        /* by RID */
        UmAccount t = out[n];
        int j = n;
        for (; j > 0 && out[j - 1].rid > t.rid; j--) out[j] = out[j - 1];
        out[j] = t;
        n++;
    }
    return n;
}

int um_accounts_list(UmAccount *out, int cap)
{
    um_lock(&g_lock);
    int n = list_locked(out, cap);
    um_unlock(&g_lock);
    return n;
}

bool um_account_get(UINT32 rid, UmAccount *a)
{
    um_lock(&g_lock);
    ensure_first();
    bool ok = read_account(rid, a);
    um_unlock(&g_lock);
    return ok;
}

/* (g_lock held) 1 found, 0 not, -1 out of memory */
static int find_locked(const char *name, UmAccount *a)
{
    UmAccount *all = kmalloc(sizeof(UmAccount) * MAX_ACCOUNTS);
    if (!all) return -1;
    int n = list_locked(all, MAX_ACCOUNTS), found = 0;
    for (int i = 0; i < n && !found; i++)
        if (ieq(all[i].name, name)) { *a = all[i]; found = 1; }
    kfree(all);
    return found;
}

bool um_account_find(const char *name, UmAccount *a)
{
    um_lock(&g_lock);
    int found = find_locked(name, a);
    um_unlock(&g_lock);
    return found > 0;
}

bool um_account_picture(UINT32 rid, char *path, int cap)
{
    char sid[48], pk[160];
    um_account_sid_string(rid, sid, sizeof(sid));
    ksnprintf(pk, sizeof(pk), PICTURE_KEY "\\%s", sid);
    if (!um_registry_get_sz(pk, "Image192", path, cap) || !path[0]) { if (cap) path[0] = 0; return false; }
    return true;
}

/* -----------------------------------------------------------------------
 * lsass
 * ----------------------------------------------------------------------- */
UM_DOOR(g_lsa, NovaLsa, "[ACCT] lsass");

UINT64 um_lsa_answer(UINT64 ptr) { return um_is_system(UM_LSASS) ? um_answer(&g_lsa, ptr) : 0; }

static UINT32 lsa(UINT32 op, NovaLsa *q)
{
    q->op = op;
    return um_ask(&g_lsa, q) ? q->status : ST_NO_LOGON_SERVERS;
}

/* (a wrong password waits, as on Windows, so they cannot be tried quickly) */
static void wait_a_second(void)
{
    for (int i = 0; i < 100; i++) sched_sleep_tick();
}

static void wipe(void *p, size_t n)
{
    volatile UINT8 *b = p;
    while (n--) *b++ = 0;
}

/* A screen's password check, on a thread of its own */
static void check_thread(void *arg)
{
    UmCheck *c = arg;
    c->q.status = lsa(c->q.op, &c->q);
    __atomic_store_n(&c->state, 2, __ATOMIC_RELEASE);
}

bool um_check_start(UmCheck *c, UINT32 op, UINT32 rid, const char *name, const char *pw)
{
    int idle = 0;
    if (!__atomic_compare_exchange_n(&c->state, &idle, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return false;
    memset(&c->q, 0, sizeof(c->q));
    c->q.op = op;
    c->q.rid = rid;
    ksnprintf(c->q.name, sizeof(c->q.name), "%s", name);
    ksnprintf(c->q.password, sizeof(c->q.password), "%s", pw);
    if (sched_create_thread("password", check_thread, c, PRIO_DESKTOP)) return true;
    c->q.status = ST_NO_MEMORY;
    __atomic_store_n(&c->state, 2, __ATOMIC_RELEASE);
    return true;
}

bool um_check_done(UmCheck *c, UINT32 *rid, UINT32 *status)
{
    if (__atomic_load_n(&c->state, __ATOMIC_ACQUIRE) != 2) return false;
    *rid = c->q.rid;
    *status = c->q.status;
    wipe(&c->q, sizeof(c->q));
    __atomic_store_n(&c->state, 0, __ATOMIC_RELEASE);
    return true;
}

/* -----------------------------------------------------------------------
 * The interactive session
 * ----------------------------------------------------------------------- */
UINT32 um_session_rid(void)
{
    UINT32 rid = g_session_rid;
    if (rid) return rid;
    char s[48];
    UmAccount a;
    rid = FIRST_RID;
    if (um_registry_get_sz(LOGONUI_KEY, "LastLoggedOnUserSID", s, sizeof(s))) {
        UINT32 r = 0;
        const char *p = strrchr(s, '-');
        for (p = p ? p + 1 : s; *p >= '0' && *p <= '9'; p++) r = r * 10 + (UINT32)(*p - '0');
        if (!strncmp(s, "S-1-5-21-1000-2000-3000-", 24) && um_account_get(r, &a) && !(a.flags & UM_ACCT_DISABLED)) rid = r;
    }
    UINT32 none = 0;
    __atomic_compare_exchange_n(&g_session_rid, &none, rid, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    return g_session_rid;
}

void um_session_set(UINT32 rid)
{
    UmAccount a;
    if (!um_account_get(rid, &a)) return;
    __atomic_store_n(&g_session_rid, rid, __ATOMIC_RELEASE);
    char sid[48], last[32], hive[80];
    um_account_sid_string(rid, sid, sizeof(sid));
    ksnprintf(hive, sizeof(hive), "User\\%s\\Software", sid);
    ksnprintf(last, sizeof(last), ".\\%s", a.name);
    um_registry_set_sz(LOGONUI_KEY, "LastLoggedOnUserSID", sid);
    um_registry_set_sz(LOGONUI_KEY, "LastLoggedOnSAMUser", last);
    um_registry_create_key(hive);
    um_lock(&g_lock);
    bool had = false;
    for (int i = 0; i < g_nsigned; i++) had |= g_signed[i] == rid;
    if (!had && g_nsigned < MAX_SESSIONS) g_signed[g_nsigned++] = rid;
    um_unlock(&g_lock);
    kprintf(had ? "[ACCT] Switched to %s (%s)\n" : "[ACCT] %s signed in (%s)\n", a.name, sid);
}

bool um_session_signed_in(UINT32 rid)
{
    um_lock(&g_lock);
    bool yes = false;
    for (int i = 0; i < g_nsigned; i++) yes |= g_signed[i] == rid;
    um_unlock(&g_lock);
    return yes;
}

int um_sessions(UINT32 *rids, int cap)
{
    um_lock(&g_lock);
    int n = 0;
    for (int i = 0; i < g_nsigned && n < cap; i++) rids[n++] = g_signed[i];
    um_unlock(&g_lock);
    return n;
}

void um_session_end(UINT32 rid)
{
    UmAccount a;
    um_lock(&g_lock);
    for (int i = 0; i < g_nsigned; i++)
        if (g_signed[i] == rid) { g_signed[i] = g_signed[--g_nsigned]; break; }
    um_unlock(&g_lock);
    if (um_account_get(rid, &a)) kprintf("[ACCT] %s signed out\n", a.name);
}

/* Whether the sign-in screen must come before the desktop: the last
 * account to sign in has a password, or there are others to choose */
bool um_account_signin_required(void)
{
    UmAccount *all = kmalloc(sizeof(UmAccount) * MAX_ACCOUNTS);
    if (!all) return false;
    int n = um_accounts_list(all, MAX_ACCOUNTS), usable = 0;
    UINT32 me = um_session_rid();
    bool pw = false;
    for (int i = 0; i < n; i++) {
        if (all[i].flags & UM_ACCT_DISABLED) continue;
        usable++;
        if (all[i].rid == me) pw = all[i].password || !all[i].profile[0];   /* (or no folder yet: signing in makes it) */
    }
    kfree(all);
    return pw || usable > 1;
}

/* -----------------------------------------------------------------------
 * NtNovaAccount(ULONG Op, PVOID In, ULONG InLength, PVOID Out, ULONG OutLength, PULONG Returned)
 *
 *   In: NOVA_ACCOUNT_REQUEST { ULONG Rid, Flags; CHAR Name[21], Password[257], OldPassword[257]; }
 *   Out: NOVA_ACCOUNT records { ULONG Rid, Flags, HasPassword; CHAR Name[21],
 *        FullName[64], Profile[96]; } (LIST: one per account), or a HANDLE
 * ----------------------------------------------------------------------- */
enum {
    ACCT_LIST, ACCT_GET, ACCT_FIND, ACCT_ADD, ACCT_DELETE, ACCT_SET_PASSWORD, ACCT_CHANGE_PASSWORD,
    ACCT_LOGON, ACCT_LOAD_PROFILE, ACCT_LOCK, ACCT_DELETE_PROFILE, ACCT_SESSION, ACCT_SIGN_OUT, ACCT_SESSIONS, ACCT_ELEVATE,
    ACCT_RENAME, ACCT_SET_FLAGS, ACCT_SET_PICTURE,
};

/* ACCT_ELEVATE (shell32's "runas", Windows' AppInfo service): in_p is a
 * handle to a process the caller created suspended; UAC's prompt
 * (wm/logon.c) asks, and on Yes (or an administrator's password) the
 * process gets the elevated token before it runs.  The token never
 * reaches the caller.  STATUS_CANCELLED for No. */
static UINT32 elevate_child(UINT64 h)
{
    UmProcess *me = UmCurrent();
    UmObject *ob;
    UmProcess *c = me ? um_proc_of(me, h, &ob) : NULL;
    if (!c || c == me) { if (c && ob) um_ob_unref(ob); return 0xC0000008u; }     /* STATUS_INVALID_HANDLE */
    UINT32 st = ST_SUCCESS;
    if (c->parent_pid != me->pid || c->exited) st = ST_ACCESS_DENIED;          /* (only a child of its own, not yet ended) */
    char path[RAMFS_PATH_MAX + 64];
    path[0] = 0;
    if (!st) {
        DesktopLock();
        if (c->exe_dir) RamfsPath(c->exe_dir, path, RAMFS_PATH_MAX);
        DesktopUnlock();
        size_t n = strlen(path);
        ksnprintf(path + n, sizeof(path) - n, "%s%s", n && path[n - 1] != '\\' ? "\\" : "", c->name);
    }
    if (!st && um_token_elevated(c->token)) { um_ob_unref(ob); return ST_SUCCESS; }   /* (its manifest's prompt did already) */
    UmObject *mine = NULL;
    if (!st) {
        IrqState s = ob_lock();
        if (me->token) mine = um_ob_ref(me->token);
        ob_unlock(s);
        if (!mine) st = ST_NO_MEMORY;
    }
    UmObject *e = st ? NULL : um_uac_elevate(mine, path, &st);
    if (mine) um_ob_unref(mine);
    if (e) {
        IrqState s = ob_lock();
        UmObject *old = c->token;
        c->token = e;                                       /* (takes our reference) */
        ob_unlock(s);
        if (old) um_ob_unref(old);
        kprintf("[UM] %s runs as administrator (runas)\n", c->name);
    }
    um_ob_unref(ob);
    return st;
}

typedef struct { UINT32 rid, flags; char name[UM_ACCOUNT_NAME_MAX + 1], password[UM_PASSWORD_MAX + 1], old[UM_PASSWORD_MAX + 1]; } AcctRequest;
typedef struct { UINT32 rid, flags, password; char name[UM_ACCOUNT_NAME_MAX + 1], full[64], profile[96]; } AcctRecord;

static void to_record(const UmAccount *a, AcctRecord *r)
{
    memset(r, 0, sizeof(*r));
    r->rid = a->rid;
    r->flags = a->flags;
    r->password = a->password;
    memcpy(r->name, a->name, sizeof(r->name));
    memcpy(r->full, a->full, sizeof(r->full));
    memcpy(r->profile, a->profile, sizeof(r->profile));
}

static UINT32 give(UINT64 out, UINT64 cap, const void *data, UINT32 len, UINT64 ret)
{
    if (ret && !NT_SUCCESS(CopyToUser((void *)(uintptr_t)ret, &len, 4))) return ST_ACCESS_VIOLATION;
    if (cap < len) return ST_BUFFER_TOO_SMALL;
    if (len && !NT_SUCCESS(CopyToUser((void *)(uintptr_t)out, data, len))) return ST_ACCESS_VIOLATION;
    return ST_SUCCESS;
}

static UINT64 sys_nova_account(UINT64 op, UINT64 in_p, UINT64 in_len, UINT64 out_p)
{
    UINT64 out_len = um_stack_arg(5), ret = um_stack_arg(6);
    if (op == ACCT_ELEVATE) return elevate_child(in_p);
    AcctRequest *rq = kzalloc(sizeof(*rq) + sizeof(NovaLsa));
    if (!rq) return ST_NO_MEMORY;
    NovaLsa *q = (NovaLsa *)(rq + 1);
    UINT32 st = ST_SUCCESS;
    if (in_p) {
        if (in_len != sizeof(*rq)) { kfree(rq); return ST_INVALID_PARAMETER; }
        if (!NT_SUCCESS(CopyFromUser(rq, (const void *)(uintptr_t)in_p, sizeof(*rq)))) { kfree(rq); return ST_ACCESS_VIOLATION; }
        rq->name[UM_ACCOUNT_NAME_MAX] = 0;
        rq->password[UM_PASSWORD_MAX] = 0;
        rq->old[UM_PASSWORD_MAX] = 0;
        q->rid = rq->rid;
        q->flags = rq->flags;
        memcpy(q->name, rq->name, sizeof(q->name));
        memcpy(q->password, rq->password, sizeof(q->password));
        memcpy(q->old, rq->old, sizeof(q->old));
    } else if (op != ACCT_LIST && op != ACCT_LOCK && op != ACCT_SESSION && op != ACCT_SESSIONS) {
        kfree(rq);
        return ST_INVALID_PARAMETER;
    }
    UmAccount a;
    AcctRecord r;
    bool admin = um_caller_is_admin();
    switch (op) {
    case ACCT_LIST: {
        UmAccount *all = kmalloc(sizeof(UmAccount) * MAX_ACCOUNTS);
        AcctRecord *recs = kmalloc(sizeof(AcctRecord) * MAX_ACCOUNTS);
        if (!all || !recs) { kfree(all); kfree(recs); st = ST_NO_MEMORY; break; }
        int n = um_accounts_list(all, MAX_ACCOUNTS);
        for (int i = 0; i < n; i++) to_record(&all[i], &recs[i]);
        st = give(out_p, out_len, recs, (UINT32)(n * sizeof(AcctRecord)), ret);
        kfree(all);
        kfree(recs);
        break;
    }
    case ACCT_GET: case ACCT_FIND:
        if (op == ACCT_GET ? !um_account_get(rq->rid, &a) : !um_account_find(rq->name, &a)) { st = ST_NO_SUCH_USER; break; }
        to_record(&a, &r);
        st = give(out_p, out_len, &r, sizeof(r), ret);
        break;
    case ACCT_ADD:
    case ACCT_DELETE:
    case ACCT_DELETE_PROFILE:
    case ACCT_SET_PASSWORD:                                         /* an administrator resets it */
    case ACCT_RENAME:                                               /* Name: the new one */
    case ACCT_SET_FLAGS: {
        static const UINT8 ops[] = {
            [ACCT_ADD] = LSA_ADD, [ACCT_DELETE] = LSA_DELETE, [ACCT_DELETE_PROFILE] = LSA_DELETE_PROFILE,
            [ACCT_SET_PASSWORD] = LSA_SET_PASSWORD, [ACCT_RENAME] = LSA_RENAME, [ACCT_SET_FLAGS] = LSA_SET_FLAGS,
        };
        bool going = op == ACCT_DELETE || op == ACCT_DELETE_PROFILE;
        if (!admin || (going && (rq->rid == um_session_rid() || um_session_signed_in(rq->rid)))) { st = ST_ACCESS_DENIED; break; }
        st = lsa(ops[op], q);
        if (!st && op == ACCT_ADD && out_p && um_account_get(q->rid, &a)) { to_record(&a, &r); st = give(out_p, out_len, &r, sizeof(r), ret); }
        break;
    }
    case ACCT_SET_PICTURE:                                          /* Password: the picture's path; own, or any for an administrator */
        st = rq->rid != um_caller_rid() && !admin ? ST_ACCESS_DENIED : lsa(LSA_SET_PICTURE, q);
        break;
    case ACCT_CHANGE_PASSWORD:                                      /* the user changes it, with the old one */
        st = lsa(LSA_CHANGE_PASSWORD, q);
        if (st == ST_WRONG_PASSWORD) wait_a_second();
        break;
    case ACCT_LOGON: {                                              /* LogonUser: a primary token */
        st = lsa(LSA_LOGON, q);
        if (st == ST_LOGON_FAILURE) wait_a_second();
        if (st) break;
        UmObject *t = um_token_new_user(q->rid, false);
        if (!t) { st = ST_NO_MEMORY; break; }
        UINT64 h = um_handle_new_object(UmCurrent(), t);
        um_ob_unref(t);
        if (!h) { st = ST_TOO_MANY_HANDLES; break; }
        UmProcess *me = UmCurrent();
        st = me && me->wow ? give(out_p, out_len, &(UINT32){ (UINT32)h }, 4, ret) : give(out_p, out_len, &h, 8, ret);
        if (st) um_close_handle(h);
        else kprintf("[ACCT] %s signed in with LogonUser\n", q->name);
        break;
    }
    case ACCT_LOAD_PROFILE: {                                       /* LoadUserProfile: own, or any for an administrator */
        if (rq->rid != um_caller_rid() && !admin) { st = ST_ACCESS_DENIED; break; }
        if (!um_account_get(rq->rid, &a)) { st = ST_NO_SUCH_USER; break; }
        if (!a.profile[0]) {
            st = lsa(LSA_PROFILE, q);
            if (!st && !um_account_get(rq->rid, &a)) st = ST_NO_SUCH_USER;
        }
        if (st) break;
        to_record(&a, &r);
        st = give(out_p, out_len, &r, sizeof(r), ret);
        break;
    }
    case ACCT_LOCK:                                                 /* LockWorkStation */
        LogonLock();
        break;
    case ACCT_SESSION: {                                            /* who is signed in, and whether the screen is locked */
        UINT32 s[2] = { um_session_rid(), LogonActive() ? 1u : 0u };
        st = give(out_p, out_len, s, sizeof(s), ret);
        break;
    }
    case ACCT_SIGN_OUT: {                                           /* ExitWindowsEx(EWX_LOGOFF): own (Rid 0), or any for an administrator */
        UINT32 rid = rq->rid ? rq->rid : UmCurrentSession();
        if (rid != um_caller_rid() && !admin) { st = ST_ACCESS_DENIED; break; }
        if (!um_session_signed_in(rid)) { st = ST_NO_SUCH_USER; break; }
        LogonSignOut(rid);
        break;
    }
    case ACCT_SESSIONS: {                                           /* the accounts signed in (WTSEnumerateSessions' list) */
        UINT32 rids[MAX_SESSIONS];
        int n = um_sessions(rids, MAX_SESSIONS);
        st = give(out_p, out_len, rids, (UINT32)(n * sizeof(UINT32)), ret);
        break;
    }
    default:
        st = ST_INVALID_INFO_CLASS;
    }
    wipe(rq, sizeof(*rq) + sizeof(NovaLsa));
    kfree(rq);
    return st;
}

void um_accounts_syscalls_init(void)
{
    um_install(SYSCALL_NtNovaAccount, sys_nova_account);
    um_lock_free(SYSCALL_NtNovaAccount);           /* (it waits for lsass) */
}
