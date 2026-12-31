/* sys.c — novashell.exe's Win32 half (sys.h) */
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <novanet.h>
#include "sys.h"

void UiNews(void);                           /* novaui.h's, which does not go with windows.h */
void UiLog(const char *fmt, ...);
bool UiThread(void (*fn)(void *), void *arg);
void UiFreshEnvironment(void);

typedef struct {
    DWORD cbSize; ULONG fMask; HWND hwnd; LPCWSTR lpVerb, lpFile, lpParameters, lpDirectory; int nShow;
    HINSTANCE hInstApp; void *lpIDList; LPCWSTR lpClass; HANDLE hkeyClass; DWORD dwHotKey;
    HANDLE hIcon; HANDLE hProcess;
} ShellExec;                                 /* SHELLEXECUTEINFOW */
__declspec(dllimport) BOOL WINAPI ShellExecuteExW(ShellExec *info);
__declspec(dllimport) BOOL WINAPI ConvertSidToStringSidW(PSID sid, LPWSTR *out);

#define PATHS SHELL_PATH

static CRITICAL_SECTION g_lock;
void SysMutex(bool take) { if (take) EnterCriticalSection(&g_lock); else LeaveCriticalSection(&g_lock); }

static void wide(const char *s, WCHAR *out, int cap)   { if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap)) out[0] = 0; }
static void narrow(const WCHAR *s, char *out, int cap) { if (!WideCharToMultiByte(CP_UTF8, 0, s, -1, out, cap, NULL, NULL)) out[0] = 0; }

/* -----------------------------------------------------------------------
 * The kernel's half
 * ----------------------------------------------------------------------- */
unsigned long long SysShell(unsigned long long arg, unsigned op, void *ptr) { return NtNovaGuiCtl(arg, SHELL_CTL, op, ptr); }

static NovaShellState g_state;

static DWORD WINAPI hear(LPVOID arg)
{
    static NovaShellState s;
    (void)arg;
    while (SysShell(0, SHELL_WAIT, &s)) {
        SysMutex(true);
        unsigned ask = g_state.ask, first = g_state.flags & SHELL_FIRST_START;
        int menu = g_state.menu, x = g_state.menu_x, y = g_state.menu_y;
        g_state = s;
        /* (what was not taken yet stays) */
        if (!(s.ask & SHELL_ASK_MENU)) { g_state.menu = menu; g_state.menu_x = x; g_state.menu_y = y; }
        g_state.ask = ((s.ask ^ ask) & SHELL_ASK_START) | ((s.ask | ask) & ~SHELL_ASK_START);
        g_state.flags |= first;
        SysMutex(false);
        UiNews();
    }
    ExitProcess(1);                          /* (not the one that the desktop started) */
}

bool SysListen(void)
{
    InitializeCriticalSection(&g_lock);
    HANDLE t = CreateThread(NULL, 0, hear, NULL, 0, NULL);
    if (t) CloseHandle(t);
    return t != NULL;
}

void SysState(NovaShellState *out)
{
    SysMutex(true);
    *out = g_state;
    g_state.ask = 0;
    g_state.flags &= ~SHELL_FIRST_START;
    SysMutex(false);
}

/* -----------------------------------------------------------------------
 * The registry
 * ----------------------------------------------------------------------- */
static bool text(HKEY k, const WCHAR *key, const WCHAR *name, char *out, int cap)
{
    WCHAR v[PATHS];
    DWORD n = sizeof(v);
    out[0] = 0;
    if (RegGetValueW(k, key, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, NULL, v, &n)) return false;
    narrow(v, out, cap);
    return true;
}

bool SysRegText(bool user, const char *key, const char *name, char *out, int cap)
{
    WCHAR k[256], n[64];
    wide(key, k, 256);
    wide(name, n, 64);
    return text(user ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE, k, n, out, cap);
}

bool SysRegSetText(const char *key, const char *name, const char *value)
{
    WCHAR k[256], n[64], v[PATHS];
    wide(key, k, 256);
    wide(name, n, 64);
    wide(value, v, PATHS);
    return RegSetKeyValueW(HKEY_CURRENT_USER, k, n, REG_SZ, v, (DWORD)((wcslen(v) + 1) * sizeof(WCHAR))) == ERROR_SUCCESS;
}

/* -----------------------------------------------------------------------
 * Accounts (NtNovaAccount: netapi32 and advapi32 ask it too)
 * ----------------------------------------------------------------------- */
static int accounts(NOVA_ACCOUNT list[32])
{
    ULONG got = 0;
    if (NtNovaAccount(NOVA_ACCOUNT_LIST, NULL, 0, list, 32 * sizeof(list[0]), &got)) return 0;
    return (int)(got / sizeof(list[0]));
}

/* The account this program runs as, and its SID as text */
static ULONG my_rid(WCHAR sid[128])
{
    HANDLE t;
    BYTE u[256];
    DWORD n;
    LPWSTR s = NULL;
    sid[0] = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
        if (GetTokenInformation(t, TokenUser, u, sizeof(u), &n) && ConvertSidToStringSidW(((TOKEN_USER *)u)->User.Sid, &s)) {
            lstrcpynW(sid, s, 128);
            LocalFree(s);
        }
        CloseHandle(t);
    }
    const WCHAR *end = wcsrchr(sid, '-');
    return end ? wcstoul(end + 1, NULL, 10) : 0;
}

void SysMe(char *name, int name_cap, char *picture, int picture_cap)
{
    static NOVA_ACCOUNT list[32];
    static WCHAR sid[128];
    static ULONG me;
    WCHAR key[256];
    if (!me) me = my_rid(sid);
    int n = accounts(list);
    snprintf(name, (size_t)name_cap, "User");
    for (int i = 0; i < n; i++)
        if (list[i].Rid == me) snprintf(name, (size_t)name_cap, "%s", list[i].FullName[0] ? list[i].FullName : list[i].Name);
    swprintf(key, 256, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\%ls", sid);
    text(HKEY_LOCAL_MACHINE, key, L"Image192", picture, picture_cap);
}

int SysOthers(SysAccount *out, int max)
{
    static NOVA_ACCOUNT list[32];
    WCHAR sid[128];
    ULONG in[32], got = 0, me = my_rid(sid);
    int n = accounts(list), k = 0;
    if (NtNovaAccount(NOVA_ACCOUNT_SESSIONS, NULL, 0, in, sizeof(in), &got)) got = 0;
    for (int i = 0; i < n && k < max; i++) {
        if (list[i].Rid == me || (list[i].Flags & NOVA_ACCOUNT_DISABLED)) continue;
        out[k].rid = list[i].Rid;
        out[k].signed_in = false;
        for (ULONG j = 0; j < got / sizeof(in[0]); j++) if (in[j] == list[i].Rid) out[k].signed_in = true;
        snprintf(out[k].name, sizeof(out[k].name), "%s", list[i].FullName[0] ? list[i].FullName : list[i].Name);
        k++;
    }
    return k;
}

/* -----------------------------------------------------------------------
 * Programs
 * ----------------------------------------------------------------------- */
typedef struct { bool elevated; WCHAR exe[PATHS], cmd[2 * PATHS], dir[PATHS]; } Run;

/* (starting one waits for its files, and for UAC's prompt if it asks for it) */
static void run(void *arg)
{
    Run *r = arg;
    char name[PATHS];
    bool ok;
    UiFreshEnvironment();
    if (r->elevated) {
        ShellExec e = { .cbSize = sizeof(e), .lpVerb = L"runas", .lpFile = r->exe, .lpParameters = r->cmd,
                                .lpDirectory = r->dir[0] ? r->dir : NULL, .nShow = SW_SHOWNORMAL };
        ok = ShellExecuteExW(&e);
    } else {
        STARTUPINFOW si = { .cb = sizeof(si) };
        PROCESS_INFORMATION pi;
        ok = CreateProcessW(r->exe, r->cmd, NULL, NULL, FALSE, 0, NULL, r->dir[0] ? r->dir : NULL, &si, &pi);
        if (ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    }
    narrow(r->exe, name, sizeof(name));
    if (!ok) UiLog("[APPS] Cannot start %s: error %lu\n", name, GetLastError());
    HeapFree(GetProcessHeap(), 0, r);
}

static void start(const char *exe, const char *cmd, const char *dir, bool elevated)
{
    Run *r = HeapAlloc(GetProcessHeap(), 0, sizeof(*r));
    if (!r) return;
    r->elevated = elevated;
    wide(exe, r->exe, PATHS);
    wide(cmd, r->cmd, 2 * PATHS);
    wide(dir ? dir : "", r->dir, PATHS);
    if (!UiThread(run, r)) HeapFree(GetProcessHeap(), 0, r);
}

void SysRun(const char *exe, const char *cmd, const char *dir)          { start(exe, cmd, dir, false); }
void SysRunElevated(const char *exe, const char *args, const char *dir) { start(exe, args, dir, true); }

unsigned long long SysFileStamp(const char *path)
{
    WCHAR w[PATHS];
    WIN32_FILE_ATTRIBUTE_DATA a;
    wide(path, w, PATHS);
    if (!GetFileAttributesExW(w, GetFileExInfoStandard, &a)) return 0;
    unsigned long long t = (unsigned long long)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime;
    return (t * 31 + a.nFileSizeLow) * 31 + a.nFileSizeHigh + 1;
}

bool SysIsGui(const char *exe)
{
    static BYTE b[64 * 1024];
    WCHAR w[PATHS];
    DWORD n = 0;
    wide(exe, w, PATHS);
    HANDLE f = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    ReadFile(f, b, sizeof(b), &n, NULL);
    CloseHandle(f);
    if (n < 0x40 || b[0] != 'M' || b[1] != 'Z') return false;
    DWORD pe = *(DWORD *)(b + 0x3C);                       /* (the subsystem is at the same place in both headers) */
    return pe < n && n - pe >= 24 + 70 && *(DWORD *)(b + pe) == IMAGE_NT_SIGNATURE &&
           *(WORD *)(b + pe + 24 + 68) == 2 /* IMAGE_SUBSYSTEM_WINDOWS_GUI */;
}

/* Windows' Start lists packaged apps from the package repository, not from
 * shortcuts; framework packages and AppListEntry="none" applications are
 * left out */
#define REPOSITORY L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages"
void SysPackages(SysPackageFn each)
{
    HKEY repo;
    WCHAR full[256];
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REPOSITORY, 0, KEY_READ, &repo)) return;
    for (DWORD i = 0, n = 256; !RegEnumKeyExW(repo, i, full, &n, NULL, NULL, NULL, NULL); i++, n = 256) {
        DWORD fw = 0, size = sizeof(fw);
        char root[PATHS], exe[PATHS], name[128], logo[PATHS], show[16], path[2 * PATHS];
        WCHAR key[512], id[128];
        HKEY apps;
        RegGetValueW(repo, full, L"Framework", RRF_RT_REG_DWORD, NULL, &fw, &size);
        if (fw || !text(repo, full, L"PackageRootFolder", root, sizeof(root))) continue;
        swprintf(key, 512, L"%ls\\Applications", full);
        if (RegOpenKeyExW(repo, key, 0, KEY_READ, &apps)) continue;
        for (DWORD j = 0, m = 128; !RegEnumKeyExW(apps, j, id, &m, NULL, NULL, NULL, NULL); j++, m = 128) {
            text(apps, id, L"AppListEntry", show, sizeof(show));
            if (!strcmp(show, "none") || !text(apps, id, L"Executable", exe, sizeof(exe))) continue;
            if (!text(apps, id, L"DisplayName", name, sizeof(name))) narrow(id, name, sizeof(name));
            text(apps, id, L"Logo", logo, sizeof(logo));
            snprintf(path, sizeof(path), "%s\\%s", root, exe);
            each(name, path, logo);
        }
        RegCloseKey(apps);
    }
    RegCloseKey(repo);
}

/* -----------------------------------------------------------------------
 * The PC
 * ----------------------------------------------------------------------- */
void SysRestart(void)  { ExitWindowsEx(EWX_REBOOT, 0); }
void SysShutDown(void) { ExitWindowsEx(EWX_SHUTDOWN, 0); }
void SysLock(void)     { LockWorkStation(); }
void SysSignOut(void)  { ExitWindowsEx(EWX_LOGOFF, 0); }

/* (it returns once the PC is awake again) */
static void sleep_now(void *arg) { (void)arg; NtInitiatePowerAction(2, 4, 0, FALSE); }   /* PowerActionSleep, PowerSystemSleeping3 */
void SysSleep(void) { UiThread(sleep_now, NULL); }

bool SysNetwork(char *out, int cap)
{
    NovaAdapter a;
    memset(&a, 0, sizeof(a));
    NtNovaSockCtl(0, NOVANET_ADAPTER, 0, &a);
    const unsigned char *ip = (const unsigned char *)&a.ip;
    if (a.flags & 1) snprintf(out, (size_t)cap, "%s: connected (%u.%u.%u.%u)", a.flags & 16 ? "Wi-Fi" : "Ethernet", ip[0], ip[1], ip[2], ip[3]);
    else snprintf(out, (size_t)cap, "%s", !(a.flags & 4) ? "No network adapter" : a.flags & 2 ? "Ethernet: getting an address..." : "Ethernet: cable unplugged");
    return a.flags & 1;
}
