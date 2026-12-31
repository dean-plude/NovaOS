/* sys.c — Settings' Win32 half (sys.h) */
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <intrin.h>
#include "../../winmm/audiodev.h"
#include "sys.h"

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define PATH_W 1024
/* NtNovaGuiCtl (kernel/um/um_gui.c) */
#define CTL_MONITOR 24
#define CTL_SET_DPI 31

__declspec(dllimport) LSTATUS WINAPI RegDeleteTreeW(HKEY k, LPCWSTR sub);
typedef struct {
    DWORD cbSize; ULONG fMask; HWND hwnd; LPCWSTR lpVerb, lpFile, lpParameters, lpDirectory; int nShow;
    HINSTANCE hInstApp; void *lpIDList; LPCWSTR lpClass; HANDLE hkeyClass; DWORD dwHotKey;
    HANDLE hIcon; HANDLE hProcess;
} ShellExec;                                               /* SHELLEXECUTEINFOW */
#define SEE_MASK_NOCLOSEPROCESS 0x40
__declspec(dllimport) BOOL WINAPI ShellExecuteExW(ShellExec *info);
__declspec(dllimport) BOOL WINAPI ConvertSidToStringSidW(PSID sid, LPWSTR *out);

static WCHAR *wide(const char *s, WCHAR *w, int cap)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap)) w[cap - 1] = 0;
    return w;
}

static void narrow(const WCHAR *w, char *s, int cap)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, s, cap, NULL, NULL)) s[cap - 1] = 0;
}

/* -----------------------------------------------------------------------
 * This PC, and NovaOS's updater
 * ----------------------------------------------------------------------- */
static bool sysctl(unsigned op, void *p) { return NtNovaGuiCtl(0, SYSTEM_CTL, op, p) != 0; }

void SysInfo(NovaSysInfo *out)
{
    static NovaSysInfo info;
    static ULONGLONG when;
    ULONGLONG now = GetTickCount64();
    if (!when || now - when > 1000) { sysctl(SYSTEM_CTL_INFO, &info); when = now; }
    *out = info;
}

bool SysIsAdmin(void)
{
    static int admin = -1;                      /* (a program's token does not change) */
    HANDLE t;
    DWORD up = 0, n;
    if (admin >= 0) return admin;
    admin = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
        if (GetTokenInformation(t, TokenElevation, &up, sizeof(up), &n)) admin = up != 0;
        CloseHandle(t);
    }
    return admin;
}

void SysCpuName(char *out, int cap)
{
    int r[4];
    char brand[49];
    __cpuid(r, (int)0x80000000);
    if ((unsigned)r[0] < 0x80000004u) { snprintf(out, (size_t)cap, "x86-64 processor"); return; }
    for (int i = 0; i < 3; i++) {
        __cpuid(r, (int)(0x80000002u + (unsigned)i));
        memcpy(brand + i * 16, r, 16);
    }
    brand[48] = 0;
    const char *p = brand;
    while (*p == ' ') p++;                      /* (padded on the left) */
    snprintf(out, (size_t)cap, "%s", p);
}

void SysUptime(char *out, int cap)
{
    U64 s = GetTickCount64() / 1000;
    unsigned h = (unsigned)(s / 3600), m = (unsigned)(s / 60 % 60), sec = (unsigned)(s % 60);
    if (h) snprintf(out, (size_t)cap, "%uh %02um %02us", h, m, sec);
    else   snprintf(out, (size_t)cap, "%um %02us", m, sec);
}

void SysMemory(U64 *total, U64 *used)
{
    MEMORYSTATUSEX m;
    memset(&m, 0, sizeof(m));
    m.dwLength = sizeof(m);
    GlobalMemoryStatusEx(&m);
    *total = m.ullTotalPhys;
    *used = m.ullTotalPhys - m.ullAvailPhys;
}

void SysDisk(NovaSysDisk *out)
{
    memset(out, 0, sizeof(*out));
    sysctl(SYSTEM_CTL_DISK, out);
}

bool SysReset(void)         { return sysctl(SYSTEM_CTL_RESET, NULL); }
void SysRestart(void)       { ExitWindowsEx(EWX_REBOOT, 0); }
bool SysRestartMenu(void)   { return NtShutdownSystem(3) == 0; }   /* (as shutdown /r /o) */

void SysUpdate(NovaSysUpdate *out)
{
    memset(out, 0, sizeof(*out));
    sysctl(SYSTEM_CTL_UPDATE, out);
}
bool SysUpdateCheck(void)   { return sysctl(SYSTEM_CTL_UPDATE_CHECK, NULL); }
bool SysUpdateInstall(void) { return sysctl(SYSTEM_CTL_UPDATE_INSTALL, NULL); }

/* -----------------------------------------------------------------------
 * Programs and threads
 * ----------------------------------------------------------------------- */
static HANDLE run(const char *exe, const char *args)
{
    WCHAR cmd[PATH_W], line[PATH_W];
    char c[PATH_W];
    snprintf(c, sizeof(c), "\"%s\"%s%s", exe, args[0] ? " " : "", args);
    wide(c, cmd, PATH_W);
    wcscpy(line, cmd);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(NULL, line, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return NULL;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

bool SysRun(const char *exe, const char *args)
{
    HANDLE h = run(exe, args);
    if (!h && GetLastError() == ERROR_ELEVATION_REQUIRED) h = SysRunAdmin(exe, args);
    if (h) CloseHandle(h);
    return h != NULL;
}

void *SysRunAdmin(const char *exe, const char *args)
{
    if (SysIsAdmin()) return run(exe, args);
    WCHAR file[PATH_W], params[PATH_W];
    ShellExec x;
    memset(&x, 0, sizeof(x));
    x.cbSize = sizeof(x);
    x.fMask = SEE_MASK_NOCLOSEPROCESS;
    x.lpVerb = L"runas";
    x.lpFile = wide(exe, file, PATH_W);
    x.lpParameters = wide(args, params, PATH_W);
    x.nShow = SW_HIDE;
    return ShellExecuteExW(&x) ? x.hProcess : NULL;
}

bool SysRunDone(void *h, unsigned *code)
{
    DWORD c = 0;
    if (WaitForSingleObject(h, 0) != WAIT_OBJECT_0) return false;
    GetExitCodeProcess(h, &c);
    CloseHandle(h);
    *code = c;
    return true;
}

typedef struct { void (*fn)(void *); void *arg; } Start;
static DWORD WINAPI thread(LPVOID p)
{
    Start s = *(Start *)p;
    free(p);
    s.fn(s.arg);
    return 0;
}

bool SysThread(void (*fn)(void *), void *arg)
{
    Start *s = malloc(sizeof(*s));
    if (!s) return false;
    *s = (Start){ fn, arg };
    HANDLE h = CreateThread(NULL, 0, thread, s, 0, NULL);
    if (!h) { free(s); return false; }
    CloseHandle(h);
    return true;
}

/* -----------------------------------------------------------------------
 * The registry
 * ----------------------------------------------------------------------- */
static HKEY root(bool user) { return user ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE; }

static HKEY open_key(bool user, const char *key, REGSAM how)
{
    WCHAR k[PATH_W];
    HKEY h;
    return RegOpenKeyExW(root(user), wide(key, k, PATH_W), 0, how, &h) ? NULL : h;
}

bool SysRegKey(bool user, const char *key, int i, char *name, int cap)
{
    HKEY h = open_key(user, key, KEY_READ);
    WCHAR w[256];
    DWORD n = COUNT(w);
    bool ok = h && !RegEnumKeyExW(h, (DWORD)i, w, &n, NULL, NULL, NULL, NULL);
    if (h) RegCloseKey(h);
    if (ok) narrow(w, name, cap);
    return ok;
}

bool SysRegHas(bool user, const char *key)
{
    HKEY h = open_key(user, key, KEY_READ);
    if (h) RegCloseKey(h);
    return h != NULL;
}

bool SysRegText(bool user, const char *key, const char *name, char *out, int cap)
{
    WCHAR k[PATH_W], v[128], w[PATH_W];
    DWORD n = sizeof(w);
    out[0] = 0;
    if (RegGetValueW(root(user), wide(key, k, PATH_W), wide(name, v, COUNT(v)), RRF_RT_REG_SZ, NULL, w, &n)) return false;
    narrow(w, out, cap);
    return true;
}

bool SysRegNumber(bool user, const char *key, const char *name, unsigned *out)
{
    WCHAR k[PATH_W], v[128];
    DWORD x = 0, n = sizeof(x);
    if (RegGetValueW(root(user), wide(key, k, PATH_W), wide(name, v, COUNT(v)), RRF_RT_REG_DWORD, NULL, &x, &n)) return false;
    *out = x;
    return true;
}

static bool set(bool user, const char *key, const char *name, DWORD type, const void *data, DWORD size)
{
    WCHAR k[PATH_W], v[128];
    HKEY h;
    if (RegCreateKeyExW(root(user), wide(key, k, PATH_W), 0, NULL, 0, KEY_SET_VALUE, NULL, &h, NULL)) return false;
    LSTATUS e = RegSetValueExW(h, wide(name, v, COUNT(v)), 0, type, data, size);
    RegCloseKey(h);
    return !e;
}

bool SysRegSetText(bool user, const char *key, const char *name, const char *value)
{
    WCHAR w[PATH_W];
    wide(value, w, PATH_W);
    return set(user, key, name, REG_SZ, w, (DWORD)(wcslen(w) + 1) * sizeof(WCHAR));
}

bool SysRegSetNumber(bool user, const char *key, const char *name, unsigned value)
{
    DWORD x = value;
    return set(user, key, name, REG_DWORD, &x, sizeof(x));
}

bool SysRegDelete(bool user, const char *key, const char *name)
{
    WCHAR v[128];
    HKEY h = open_key(user, key, KEY_SET_VALUE);
    bool ok = h && !RegDeleteValueW(h, wide(name, v, COUNT(v)));
    if (h) RegCloseKey(h);
    return ok;
}

bool SysRegDeleteKey(bool user, const char *key)
{
    WCHAR k[PATH_W];
    return !RegDeleteTreeW(root(user), wide(key, k, PATH_W));
}

/* -----------------------------------------------------------------------
 * Displays
 * ----------------------------------------------------------------------- */
static int monitor(int i, SysMonitor *m)                   /* how many there are */
{
    INT32 v[11] = { 0 };                        /* { count, x, y, w, h, the work area, scale, DPI } */
    if (!NtNovaGuiCtl(0, CTL_MONITOR, (ULONG_PTR)i, v)) return 0;
    if (m) *m = (SysMonitor){ v[1], v[2], v[3], v[4], v[9], v[10] };
    return v[0];
}

int  SysMonitors(void)                       { return monitor(0, NULL); }
bool SysMonitorAt(int i, SysMonitor *out)
{
    memset(out, 0, sizeof(*out));
    return i >= 0 && monitor(i, out) > 0;
}

static const WCHAR *head_name(int i, WCHAR name[32])
{
    swprintf(name, 32, L"\\\\.\\DISPLAY%d", i + 1);
    return name;
}

bool SysHeadMode(int i, int n, int *w, int *h)
{
    DEVMODEW m;
    WCHAR name[32];
    memset(&m, 0, sizeof(m));
    m.dmSize = sizeof(m);
    *w = *h = 0;
    if (!EnumDisplaySettingsW(head_name(i, name), n < 0 ? ENUM_CURRENT_SETTINGS : (DWORD)n, &m)) return false;
    *w = (int)m.dmPelsWidth;
    *h = (int)m.dmPelsHeight;
    return true;
}

int SysHeadModes(int i)
{
    int n = 0, w, h;
    while (n < 64 && SysHeadMode(i, n, &w, &h)) n++;
    return n;
}

static bool change(int i, DEVMODEW *m)
{
    WCHAR name[32];
    m->dmSize = sizeof(*m);
    return ChangeDisplaySettingsExW(head_name(i, name), m, NULL, CDS_UPDATEREGISTRY, NULL) == DISP_CHANGE_SUCCESSFUL;
}

bool SysSetHeadMode(int i, int w, int h)
{
    DEVMODEW m;
    memset(&m, 0, sizeof(m));
    m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    m.dmPelsWidth = (DWORD)w;
    m.dmPelsHeight = (DWORD)h;
    return change(i, &m);
}

bool SysSetHeadPlace(int i, int x, int y)
{
    INT32 in[7] = { i, 0, 0, CDS_UPDATEREGISTRY, 1, x, y };   /* (logical pixels, as SysMonitorAt gives them) */
    int w, h;
    if (!SysHeadMode(i, -1, &w, &h)) return false;
    in[1] = w;
    in[2] = h;
    return (LONG)NtNovaGuiCtl(0, 26 /* CTL_SET_HEAD */, 0, in) == DISP_CHANGE_SUCCESSFUL;
}

bool SysSetHeadDpi(int i, int dpi)
{
    INT32 in[3] = { i, dpi, CDS_UPDATEREGISTRY };
    return (LONG)NtNovaGuiCtl(0, CTL_SET_DPI, 0, in) == DISP_CHANGE_SUCCESSFUL;
}

/* -----------------------------------------------------------------------
 * Sound
 * ----------------------------------------------------------------------- */
int SysSounds(bool capture, SysSound out[SYS_SOUND_MAX])
{
    AudioDeviceList l;
    int n = (int)audio_devices(capture, &l);
    if (n > SYS_SOUND_MAX) n = SYS_SOUND_MAX;
    for (int i = 0; i < n; i++) {
        UINT32 v[3] = { 0, 0, 0 };
        audio_get_volume(capture, l.dev[i].id, v);
        out[i] = (SysSound){ l.dev[i].id, v[0] > v[1] ? v[0] : v[1], l.dev[i].is_default != 0, v[2] != 0, "" };
        snprintf(out[i].name, sizeof(out[i].name), "%s", l.dev[i].name);
    }
    return n;
}

void SysSoundVolume(bool capture, unsigned id, unsigned volume)
{
    UINT32 v[3] = { volume, volume, 0 };
    audio_set_volume(capture, id, v);
}

void SysSoundDefault(bool capture, unsigned id) { NtNovaAudioCtl(0, 11, id, (void *)(ULONG_PTR)capture); }

/* -----------------------------------------------------------------------
 * Accounts (NtNovaAccount: netapi32 and advapi32 ask it too)
 * ----------------------------------------------------------------------- */
#define PICTURES "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\"

static unsigned account(ULONG op, unsigned rid, unsigned flags, const char *name, const char *password, const char *old,
                        NOVA_ACCOUNT *out)
{
    NOVA_ACCOUNT_REQUEST rq;
    ULONG got = 0;
    memset(&rq, 0, sizeof(rq));
    rq.Rid = rid;
    rq.Flags = flags;
    if (name) snprintf(rq.Name, sizeof(rq.Name), "%s", name);
    if (password) snprintf(rq.Password, sizeof(rq.Password), "%s", password);
    if (old) snprintf(rq.OldPassword, sizeof(rq.OldPassword), "%s", old);
    unsigned st = (unsigned)NtNovaAccount(op, &rq, sizeof(rq), out, out ? sizeof(*out) : 0, &got);
    SecureZeroMemory(&rq, sizeof(rq));
    return st;
}

static void to_account(const NOVA_ACCOUNT *a, SysAccount *o)
{
    memset(o, 0, sizeof(*o));
    o->rid = a->Rid;
    o->admin = (a->Flags & NOVA_ACCOUNT_ADMIN) != 0;
    o->disabled = (a->Flags & NOVA_ACCOUNT_DISABLED) != 0;
    o->password = a->HasPassword != 0;
    snprintf(o->name, sizeof(o->name), "%s", a->Name);
    snprintf(o->full, sizeof(o->full), "%s", a->FullName);
    snprintf(o->profile, sizeof(o->profile), "%s", a->Profile);
}

int SysAccounts(SysAccount out[SYS_ACCOUNTS_MAX])
{
    static NOVA_ACCOUNT list[32];
    ULONG got = 0;
    if (NtNovaAccount(NOVA_ACCOUNT_LIST, NULL, 0, list, sizeof(list), &got)) return 0;
    int n = (int)(got / sizeof(list[0]));
    if (n > SYS_ACCOUNTS_MAX) n = SYS_ACCOUNTS_MAX;
    for (int i = 0; i < n; i++) to_account(&list[i], &out[i]);
    return n;
}

bool SysAccountGet(unsigned rid, SysAccount *out)
{
    NOVA_ACCOUNT a;
    memset(out, 0, sizeof(*out));
    if (account(NOVA_ACCOUNT_GET, rid, 0, NULL, NULL, NULL, &a)) return false;
    to_account(&a, out);
    return true;
}

unsigned SysAccountMe(void)
{
    ULONG s[2] = { 0, 0 }, got;
    NtNovaAccount(NOVA_ACCOUNT_SESSION, NULL, 0, s, sizeof(s), &got);
    return s[0];
}

bool SysAccountSignedIn(unsigned rid)
{
    ULONG rids[32], got = 0;
    if (NtNovaAccount(NOVA_ACCOUNT_SESSIONS, NULL, 0, rids, sizeof(rids), &got)) return false;
    for (ULONG i = 0; i < got / sizeof(rids[0]); i++) if (rids[i] == rid) return true;
    return false;
}

unsigned SysAccountAdd(const char *name, const char *password, bool admin)
{
    return account(NOVA_ACCOUNT_ADD, 0, admin ? NOVA_ACCOUNT_ADMIN : 0, name, password, NULL, NULL);
}

unsigned SysAccountSetAdmin(const SysAccount *a, bool admin)
{
    return account(NOVA_ACCOUNT_SET_FLAGS, a->rid, (admin ? NOVA_ACCOUNT_ADMIN : 0) | (a->disabled ? NOVA_ACCOUNT_DISABLED : 0),
                   NULL, NULL, NULL, NULL);
}

unsigned SysAccountPassword(unsigned rid, const char *now, const char *to)
{
    return account(NOVA_ACCOUNT_CHANGE_PASSWORD, rid, 0, NULL, to, now, NULL);
}

unsigned SysAccountRemove(unsigned rid)
{
    unsigned st = account(NOVA_ACCOUNT_DELETE, rid, 0, NULL, NULL, NULL, NULL);
    if (!st) account(NOVA_ACCOUNT_DELETE_PROFILE, rid, 0, NULL, NULL, NULL, NULL);
    return st;
}

unsigned SysAccountSetPicture(unsigned rid, const char *path)
{
    return account(NOVA_ACCOUNT_SET_PICTURE, rid, 0, NULL, path, NULL, NULL);
}

/* The accounts' SIDs are this PC's and the RID: the user's own with
 * another RID at its end */
bool SysAccountPicture(unsigned rid, char *path, int cap)
{
    static char pc[128];
    char key[256];
    if (!pc[0]) {
        HANDLE t;
        BYTE u[256];
        DWORD n;
        LPWSTR s = NULL;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
            if (GetTokenInformation(t, TokenUser, u, sizeof(u), &n) && ConvertSidToStringSidW(((TOKEN_USER *)u)->User.Sid, &s)) {
                narrow(s, pc, sizeof(pc));
                LocalFree(s);
                char *end = strrchr(pc, '-');
                if (end) end[1] = 0;
            }
            CloseHandle(t);
        }
    }
    snprintf(key, sizeof(key), PICTURES "%s%u", pc, rid);
    return SysRegText(false, key, "Image192", path, cap) && path[0];
}

/* -----------------------------------------------------------------------
 * The network
 * ----------------------------------------------------------------------- */
void SysAdapter(NovaAdapter *out)
{
    memset(out, 0, sizeof(*out));
    NtNovaSockCtl(0, NOVANET_ADAPTER, 0, out);
}

void SysNetConfig(NovaNetConfig *out)
{
    memset(out, 0, sizeof(*out));
    NtNovaSockCtl(0, NOVANET_CONFIG, 0, out);
}

int SysSetNetConfig(NovaNetConfig *c)
{
    LONG_PTR r = NtNovaSockCtl(0, NOVANET_CONFIG, 1, c);
    return r < 0 ? -1 : (int)r;
}

__declspec(dllimport) PCWSTR WINAPI InetNtopW(int family, const void *addr, PWSTR out, size_t cap);
void SysIp6Text(const unsigned char addr[16], char *out, int cap)
{
    WCHAR w[64] = L"";
    InetNtopW(23 /* AF_INET6 */, addr, w, COUNT(w));
    narrow(w, out, cap);
}

unsigned SysFirewall(unsigned op, void *request, long long *result)
{
    LONG_PTR r = NtNovaSockCtl(0, NOVAFW_FW, op, request);
    if (result) *result = r;
    return op == NOVAFWC_CURRENT || op == NOVAFWC_RULE_COUNT ? 0 : (unsigned)r;
}

/* -----------------------------------------------------------------------
 * The desktop's choices
 * ----------------------------------------------------------------------- */
bool SysSetTheme(unsigned theme) { return sysctl(SYSTEM_CTL_THEME, &theme); }

static bool send_path(unsigned op, const char *s)
{
    char p[NOVASYS_PATH];
    memset(p, 0, sizeof(p));
    if (strlen(s) >= sizeof(p)) return false;
    strcpy(p, s);
    return sysctl(op, p);
}

bool SysSetPicture(const char *path) { return send_path(SYSTEM_CTL_PICTURE, path); }
bool SysSetIconSet(const char *name) { return send_path(SYSTEM_CTL_ICONSET, name); }
