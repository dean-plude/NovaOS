/*
 * lsass.exe — the Local Security Authority: passwords, changes to the
 * local accounts and their profiles
 *
 * The desktop starts it before the sign-in screen, as the system, and
 * again if it ends (kernel/wm/desktop.c).  The kernel asks (novalsa.h),
 * for the sign-in screen, UAC's prompt and the programs that call
 * NtNovaAccount, having looked at who they are.  Accounts are in the
 * registry, where Windows has them:
 *
 *   HKLM\SAM\SAM\Domains\Account NextRid, and Users\<RID as 8 hex digits>:
 *   Name, FullName, Flags (LSA_*) and Hash: the password's Argon2id hash
 *   with its salt and cost, HASH_* below (none: it has no password)
 *
 * which only this program may open (kernel/um/um_registry.c).  The kernel
 * makes the first account and reads the others (kernel/um/um_accounts.c).
 *
 * Profiles are made at an account's first sign-in: C:\Users\<name> with its
 * folders, HKEY_USERS\<SID>, and ProfileList\<SID>.
 */
#include <windows.h>
#include <winternl.h>
#include <novasys.h>
#include <novalsa.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "monocypher.h"

#define ST_NO_MEMORY            0xC0000017u
#define ST_CANNOT_MAKE          0xC000003Bu     /* STATUS_OBJECT_PATH_SYNTAX_BAD */
#define ST_INVALID_ACCOUNT_NAME 0xC0000062u
#define ST_USER_EXISTS          0xC0000063u
#define ST_NO_SUCH_USER         0xC0000064u
#define ST_LAST_ADMIN           0xC0000069u
#define ST_WRONG_PASSWORD       0xC000006Au
#define ST_LOGON_FAILURE        0xC000006Du
#define ST_ACCOUNT_DISABLED     0xC0000072u

#define SAM          "SAM\\SAM\\Domains\\Account"
#define USERS        SAM "\\Users"
#define PROFILE_LIST "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList\\"
#define PICTURES     "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\"
#define FIRST_RID    1001

typedef struct {
    unsigned rid, flags;
    char     name[LSA_NAME_MAX + 1];
} Account;


static void say(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = snprintf(line, sizeof(line), "[ACCT] ");
    vsnprintf(line + n, sizeof(line) - n - 1, fmt, ap);
    va_end(ap);
    strcat(line, "\n");
    OutputDebugStringA(line);
}

/* -----------------------------------------------------------------------
 * The registry
 * ----------------------------------------------------------------------- */
typedef struct { char s[200]; } Path;

static Path user_key(unsigned rid) { Path p; snprintf(p.s, sizeof(p.s), USERS "\\%08X", rid); return p; }
static Path sid_path(const char *before, unsigned rid, const char *after)
{
    Path p;
    snprintf(p.s, sizeof(p.s), "%sS-1-5-21-1000-2000-3000-%u%s", before, rid, after);
    return p;
}

static bool get(Path key, const char *name, DWORD type, void *out, DWORD cap)
{
    DWORD t, n = cap;
    if (type == REG_SZ) *(char *)out = 0;
    return !RegGetValueA(HKEY_LOCAL_MACHINE, key.s, name, RRF_RT_ANY, &t, out, &n) && t == type && (type != REG_BINARY || n == cap);
}

static bool set(Path key, const char *name, DWORD type, const void *data, DWORD n)
{
    HKEY k;
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, key.s, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) return false;
    bool ok = !RegSetValueExA(k, name, 0, type, data, n);
    RegCloseKey(k);
    return ok;
}
static bool set_text(Path key, const char *name, const char *s) { return set(key, name, REG_SZ, s, (DWORD)strlen(s) + 1); }
static bool set_number(Path key, const char *name, DWORD v)     { return set(key, name, REG_DWORD, &v, 4); }

/* -----------------------------------------------------------------------
 * Accounts
 * ----------------------------------------------------------------------- */
static bool account(unsigned rid, Account *a)
{
    memset(a, 0, sizeof(*a));
    a->rid = rid;
    if (!get(user_key(rid), "Name", REG_SZ, a->name, sizeof(a->name)) || !a->name[0]) return false;
    get(user_key(rid), "Flags", REG_DWORD, &a->flags, 4);
    return true;
}

static bool is_admin(unsigned flags) { return (flags & (LSA_ADMIN | LSA_DISABLED)) == LSA_ADMIN; }

/* The account called @name (as Windows compares them) in @a, or, @name
 * NULL, how many administrators can sign in */
static int look(const char *name, Account *a)
{
    HKEY k;
    int admins = 0;
    bool found = false;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, USERS, 0, KEY_READ, &k)) return 0;
    for (DWORD i = 0; !found; i++) {
        char sub[16], *end;
        DWORD n = sizeof(sub);
        LONG e = RegEnumKeyExA(k, i, sub, &n, NULL, NULL, NULL, NULL);
        if (e == ERROR_MORE_DATA) continue;                 /* (no account's) */
        if (e) break;
        unsigned rid = strtoul(sub, &end, 16);
        if (n != 8 || *end || !account(rid, a)) continue;
        if (name) found = !_stricmp(a->name, name);
        else admins += is_admin(a->flags);
    }
    RegCloseKey(k);
    return name ? found : admins;
}

/* Windows' rules for a user name: 1-20 characters, not only dots and
 * spaces, none of " / \ [ ] : ; | = , + * ? < > @ */
static bool name_ok(const char *n)
{
    size_t len = strlen(n);
    bool real = false;
    if (!len || len > LSA_NAME_MAX) return false;
    for (const char *p = n; *p; p++) {
        if (*p < 0x20 || *p > 0x7E || strchr("\"/\\[]:;|=,+*?<>@", *p)) return false;
        if (*p != '.' && *p != ' ') real = true;
    }
    return real && n[len - 1] != '.' && n[0] != ' ' && n[len - 1] != ' ';
}

/* -----------------------------------------------------------------------
 * Passwords
 * ----------------------------------------------------------------------- */
#pragma pack(push, 1)
typedef struct {
    unsigned char version;              /* 1 */
    unsigned      blocks, passes;       /* Argon2id's cost: KiB of memory, passes over it */
    unsigned char salt[16], hash[32];
} Hash;
#pragma pack(pop)

static bool hash_password(const char *pw, const Hash *h, unsigned char out[32])
{
    void *work = malloc((size_t)h->blocks * 1024);
    if (!work) return false;
    crypto_argon2_config cfg = { CRYPTO_ARGON2_ID, h->blocks, h->passes, 1 };
    crypto_argon2_inputs in = { (const uint8_t *)pw, h->salt, (uint32_t)strlen(pw), sizeof(h->salt) };
    crypto_argon2(out, 32, work, cfg, in, crypto_argon2_no_extras);
    crypto_wipe(work, (size_t)h->blocks * 1024);
    free(work);
    return true;
}

static unsigned store_password(unsigned rid, const char *pw)
{
    if (!pw[0]) {
        HKEY k;
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, user_key(rid).s, 0, KEY_SET_VALUE, &k)) return ST_NO_SUCH_USER;
        LONG e = RegDeleteValueA(k, "Hash");
        RegCloseKey(k);
        return e && e != ERROR_FILE_NOT_FOUND ? ST_NO_MEMORY : 0;
    }
    Hash h = { .version = 1, .blocks = 2048, .passes = 3 };
    bool ok = SystemFunction036(h.salt, sizeof(h.salt)) && hash_password(pw, &h, h.hash) &&
              set(user_key(rid), "Hash", REG_BINARY, &h, sizeof(h));
    crypto_wipe(&h, sizeof(h));
    return ok ? 0 : ST_NO_MEMORY;
}

/* Whether @pw is @rid's password (an account without one takes "") */
static bool password_ok(unsigned rid, const char *pw)
{
    Hash h;
    unsigned char got[32];
    DWORD n = sizeof(h);
    LONG e = RegGetValueA(HKEY_LOCAL_MACHINE, user_key(rid).s, "Hash", RRF_RT_REG_BINARY, NULL, &h, &n);
    if (e == ERROR_FILE_NOT_FOUND) return !pw[0];
    if (e || n != sizeof(h) || h.version != 1 || h.blocks < 8 || h.blocks > 65536 || !h.passes || h.passes > 16 ||
        !hash_password(pw, &h, got)) return false;
    bool ok = !crypto_verify32(got, h.hash);
    crypto_wipe(got, sizeof(got));
    crypto_wipe(&h, sizeof(h));
    return ok;
}

/* -----------------------------------------------------------------------
 * Profiles
 * ----------------------------------------------------------------------- */
/* The folder, which its user, SYSTEM and Administrators have full control
 * of, and with it everything in it (as Windows makes C:\Users\<name>) */
static bool make_home(const char *path, unsigned rid)
{
    char sddl[200];
    Path sid = sid_path("", rid, "");
    snprintf(sddl, sizeof(sddl), "O:%sD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;%s)", sid.s, sid.s);
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(sddl, 1, &sa.lpSecurityDescriptor, NULL)) return false;
    bool ok = CreateDirectoryA(path, &sa);
    LocalFree(sa.lpSecurityDescriptor);
    return ok;
}

/* Make sure @rid's profile is there: its folders, its HKEY_USERS hive and
 * its ProfileList entry */
static unsigned make_profile(unsigned rid)
{
    static const char *const folders[] = {
        "Desktop", "Documents", "Downloads", "Music", "Pictures", "Videos",
        "AppData", "AppData\\Roaming", "AppData\\LocalLow", "AppData\\Local", "AppData\\Local\\Temp",
    };
    Account a;
    char path[96], sub[128];
    HKEY k;
    Path entry = sid_path(PROFILE_LIST, rid, "");
    if (!account(rid, &a)) return ST_NO_SUCH_USER;
    if (!RegCreateKeyExA(HKEY_USERS, sid_path("", rid, "\\Software").s, 0, NULL, 0, KEY_READ, NULL, &k, NULL)) RegCloseKey(k);
    if (get(entry, "ProfileImagePath", REG_SZ, path, sizeof(path)) && path[0]) return 0;
    CreateDirectoryA("C:\\Users", NULL);
    snprintf(path, sizeof(path), "C:\\Users\\%s", a.name);
    if (!make_home(path, rid)) {
        snprintf(path, sizeof(path), "C:\\Users\\%s.NOVA-PC", a.name);         /* (an old one's folder) */
        if (!make_home(path, rid)) {
            say("Cannot make the profile %s (error %lu)", path, (unsigned long)GetLastError());
            return ST_CANNOT_MAKE;
        }
    }
    for (unsigned i = 0; i < sizeof(folders) / sizeof(folders[0]); i++) {
        snprintf(sub, sizeof(sub), "%s\\%s", path, folders[i]);
        CreateDirectoryA(sub, NULL);
    }
    if (!set_text(entry, "ProfileImagePath", path) || !set_number(entry, "State", 0)) return ST_NO_MEMORY;
    say("Profile %s made for %s", path, a.name);
    return 0;
}

/* Delete @path and everything in it (drive C: has no links) */
static void delete_tree(const char *path)
{
    char *sub = malloc(1024);
    WIN32_FIND_DATAA f;
    if (!sub) return;
    snprintf(sub, 1024, "%s\\*", path);
    HANDLE h = FindFirstFileA(sub, &f);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(f.cFileName, ".") || !strcmp(f.cFileName, "..")) continue;
            if (snprintf(sub, 1024, "%s\\%s", path, f.cFileName) >= 1024) continue;
            if (f.dwFileAttributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesA(sub, FILE_ATTRIBUTE_NORMAL);
            if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileA(sub);
            else delete_tree(sub);
        } while (FindNextFileA(h, &f));
        FindClose(h);
    }
    free(sub);
    RemoveDirectoryA(path);
}

static unsigned delete_profile(unsigned rid)
{
    char path[96];
    Path entry = sid_path(PROFILE_LIST, rid, "");
    if (!get(entry, "ProfileImagePath", REG_SZ, path, sizeof(path))) return ST_NO_SUCH_USER;
    if (!_strnicmp(path, "C:\\Users\\", 9) && path[9]) delete_tree(path);      /* (never the first account's C:\) */
    RegDeleteTreeA(HKEY_USERS, sid_path("", rid, "").s);
    RegDeleteTreeA(HKEY_LOCAL_MACHINE, entry.s);
    say("Profile %s deleted", path);
    return 0;
}

/* -----------------------------------------------------------------------
 * What the kernel asks
 * ----------------------------------------------------------------------- */
static unsigned add(NovaLsa *q)
{
    Account a;
    DWORD rid;
    Path sam = { SAM };
    if (!name_ok(q->name)) return ST_INVALID_ACCOUNT_NAME;
    if (look(q->name, &a)) return ST_USER_EXISTS;
    if (!get(sam, "NextRid", REG_DWORD, &rid, 4) || rid <= FIRST_RID) rid = FIRST_RID + 1;
    Path k = user_key(rid);
    /* (RIDs are never reused; the name comes last: without one it is no account) */
    unsigned st = set_number(sam, "NextRid", rid + 1) && set_text(k, "FullName", "") &&
                  set_number(k, "Flags", q->flags & (LSA_ADMIN | LSA_DISABLED)) ? store_password(rid, q->password) : ST_NO_MEMORY;
    if (!st && !set_text(k, "Name", q->name)) st = ST_NO_MEMORY;
    if (st) { RegDeleteTreeA(HKEY_LOCAL_MACHINE, k.s); return st; }
    say("Account %s added (%s, %s)", q->name, sid_path("", rid, "").s, q->flags & LSA_ADMIN ? "administrator" : "standard user");
    q->rid = rid;
    return 0;
}

static unsigned set_password(const Account *a, const char *pw)
{
    unsigned st = store_password(a->rid, pw);
    if (!st) say("%s's password %s", a->name, pw[0] ? "set" : "removed");
    return st;
}

static unsigned rename_account(const Account *a, const char *name)
{
    Account other;
    if (!name_ok(name)) return ST_INVALID_ACCOUNT_NAME;
    if (look(name, &other) && other.rid != a->rid) return ST_USER_EXISTS;
    return set_text(user_key(a->rid), "Name", name) ? 0 : ST_NO_MEMORY;
}

/* The account's type: the last administrator stays one */
static unsigned set_flags(const Account *a, unsigned flags)
{
    Account any;
    flags &= LSA_ADMIN | LSA_DISABLED;
    if (is_admin(a->flags) && !is_admin(flags) && look(NULL, &any) <= 1) return ST_LAST_ADMIN;
    if (!set_number(user_key(a->rid), "Flags", flags)) return ST_NO_MEMORY;
    say("%s is now %s%s", a->name, flags & LSA_ADMIN ? "an administrator" : "a standard user",
        flags & LSA_DISABLED ? " (disabled)" : "");
    return 0;
}

static unsigned set_picture(unsigned rid, const char *path)
{
    Path k = sid_path(PICTURES, rid, "");
    if (!path[0]) { RegDeleteTreeA(HKEY_LOCAL_MACHINE, k.s); return 0; }
    return set_text(k, "Image192", path) && set_text(k, "Image96", path) ? 0 : ST_NO_MEMORY;
}

static unsigned delete_account(const Account *a)
{
    Account any;
    if (is_admin(a->flags) && look(NULL, &any) <= 1) return ST_LAST_ADMIN;
    if (RegDeleteTreeA(HKEY_LOCAL_MACHINE, user_key(a->rid).s)) return ST_NO_MEMORY;
    set_picture(a->rid, "");
    say("Account %s deleted", a->name);
    return 0;
}

static unsigned answer(NovaLsa *q)
{
    Account a;
    switch (q->op) {
    case LSA_ADD:            return add(q);
    case LSA_DELETE_PROFILE: return delete_profile(q->rid);
    case LSA_PROFILE:        return make_profile(q->rid);
    case LSA_LOGON:
        if (!look(q->name, &a)) return ST_LOGON_FAILURE;
        q->rid = a.rid;
        strcpy(q->name, a.name);
        break;
    default:
        if (!account(q->rid, &a)) return q->op == LSA_SIGN_IN ? ST_LOGON_FAILURE : ST_NO_SUCH_USER;
    }
    switch (q->op) {
    case LSA_LOGON:
    case LSA_SIGN_IN:
        if (!password_ok(a.rid, q->password)) {
            if (q->op == LSA_LOGON) say("Sign-in as %s refused: wrong password", a.name);
            return ST_LOGON_FAILURE;
        }
        if (a.flags & LSA_DISABLED) return ST_ACCOUNT_DISABLED;
        return q->op == LSA_SIGN_IN ? make_profile(a.rid) : 0;
    case LSA_CHANGE_PASSWORD: return password_ok(a.rid, q->old) ? set_password(&a, q->password) : ST_WRONG_PASSWORD;
    case LSA_SET_PASSWORD:    return set_password(&a, q->password);
    case LSA_RENAME:          return rename_account(&a, q->name);
    case LSA_SET_FLAGS:       return set_flags(&a, q->flags);
    case LSA_SET_PICTURE:     return set_picture(a.rid, q->password);
    case LSA_DELETE:          return delete_account(&a);
    }
    return 0xC0000003u;                                      /* STATUS_INVALID_INFO_CLASS */
}

int main(void)
{
    static NovaLsa q;
    say("lsass: ready");
    while (NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_LSA, &q)) {
        q.status = answer(&q);
        crypto_wipe(q.password, sizeof(q.password));
        crypto_wipe(q.old, sizeof(q.old));
    }
    printf("lsass: the Local Security Authority; NovaOS starts it\n");
    return 1;
}
