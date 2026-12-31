/*
 * shell.c — novaui.dll's share of the shell: the desktop's theme, opening
 * things as the desktop does, drives, file operations, files on the
 * clipboard, folder watches and the environment (novaui.h)
 */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <winternl.h>
#include "surface.h"

#define CTL_SHELL_OPEN 66                                  /* kernel/um/um_gui.c */
#define PATH_W 1024                                        /* novaui.h's UI_PATH_MAX */
#define PERSONALIZE L"Software\\NovaOS\\Personalization"   /* Settings writes it */

typedef struct {
    HWND hwnd; UINT wFunc; LPCWSTR pFrom, pTo; WORD fFlags; BOOL fAnyOperationsAborted;
    LPVOID hNameMappings; LPCWSTR lpszProgressTitle;
} FileOp;
__declspec(dllimport) int  WINAPI SHFileOperationW(FileOp *op);
__declspec(dllimport) UINT WINAPI DragQueryFileW(HANDLE drop, UINT i, LPWSTR buf, UINT n);
__declspec(dllimport) HANDLE WINAPI FindFirstChangeNotificationW(LPCWSTR path, BOOL sub, DWORD filter);
__declspec(dllimport) BOOL WINAPI FindNextChangeNotification(HANDLE h);
__declspec(dllimport) BOOL WINAPI FindCloseChangeNotification(HANDLE h);
#define NOTIFY_CHANGES 0x1B                                /* names, folder names, sizes and write times */

static bool wide(const char *s, WCHAR *w) { return MultiByteToWideChar(CP_UTF8, 0, s, -1, w, PATH_W) > 0; }

/* -----------------------------------------------------------------------
 * Personalization
 * ----------------------------------------------------------------------- */
static bool setting(const WCHAR *name, WCHAR *out, DWORD cap)
{
    DWORD n = cap * sizeof(WCHAR);
    return RegGetValueW(HKEY_CURRENT_USER, PERSONALIZE, name, 0x02 /* RRF_RT_REG_SZ */, NULL, out, &n) == ERROR_SUCCESS;
}

/* (looked up at most once a second: a window asks as it draws) */
bool UiAurora(void)
{
    static ULONGLONG when;
    static bool aurora;
    ULONGLONG now = GetTickCount64();
    if (!when || now - when > 1000) {
        WCHAR t[32];
        aurora = !setting(L"Theme", t, 32) || !wcscmp(t, L"Aurora");
        when = now;
    }
    return aurora;
}

/* -----------------------------------------------------------------------
 * The icon set: the user's images for files,
 * folders and This PC, in C:\Windows\Web\Icons\NAME
 * ----------------------------------------------------------------------- */
typedef struct GdiIcon GdiIcon;
GdiIcon *IconLoad(const void *data, size_t len);
GdiIcon *IconFromPng(const void *png, size_t len);
GdiIcon *IconFromPe(const void *pe, size_t len);
void IconFree(GdiIcon *ic);
GdiIcon *UiLoadFileIcon(const char *path);

/* appinfo.h's (IconKey) */
enum { K_FOLDER = 10, K_FILE = 15, K_PC, K_COUNT };
const char *IconKeyName(int k);
int AppIconKey(int app);

static GdiIcon *set_icon(int k)
{
    static GdiIcon *icons[K_COUNT];
    static WCHAR set[256];
    static ULONGLONG when;
    ULONGLONG now = GetTickCount64();
    if (!when || now - when > 1000) {
        WCHAR s[256];
        if (!setting(L"IconSet", s, 256)) s[0] = 0;
        when = now;
        if (wcscmp(s, set)) {
            wcscpy(set, s);
            for (int i = 0; i < K_COUNT; i++) {
                IconFree(icons[i]);
                icons[i] = NULL;
                for (int png = 0; png < 2 && set[0] && !icons[i]; png++) {
                    WCHAR w[PATH_W];
                    char path[PATH_W];
                    swprintf(w, PATH_W, L"C:\\Windows\\Web\\Icons\\%ls\\%hs.%ls", set, IconKeyName(i), png ? L"png" : L"ico");
                    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, path, sizeof(path), NULL, NULL) > 0) icons[i] = UiLoadFileIcon(path);
                }
            }
        }
    }
    return icons[k];
}

GdiIcon *IconSetFile(void)    { return set_icon(K_FILE); }
GdiIcon *IconSetPc(void)      { return set_icon(K_PC); }
GdiIcon *IconSetFolder(int k) { return k >= 0 && K_FOLDER + k < K_FILE ? set_icon(K_FOLDER + k) : NULL; }
GdiIcon *IconSetApp(int app)  { int k = AppIconKey(app); return k >= 0 ? set_icon(k) : NULL; }

/* Read through a mapping: of a large program only its icon is */
GdiIcon *UiLoadFileIcon(const char *path)
{
    WCHAR w[PATH_W];
    if (!wide(path, w)) return NULL;
    HANDLE f = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER size;
    GdiIcon *ic = NULL;
    if (GetFileSizeEx(f, &size) && size.QuadPart > 8) {
        HANDLE m = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL);
        const unsigned char *d = m ? MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : NULL;
        if (d) {
            size_t n = (size_t)size.QuadPart;
            ic = d[0] == 'M' && d[1] == 'Z' ? IconFromPe(d, n) : d[0] == 0x89 && d[1] == 'P' ? IconFromPng(d, n) : IconLoad(d, n);
            UnmapViewOfFile(d);
        }
        if (m) CloseHandle(m);
    }
    CloseHandle(f);
    return ic;
}

/* -----------------------------------------------------------------------
 * Opening, drives
 * ----------------------------------------------------------------------- */
bool UiOpen(const char *path)
{
    char p[PATH_W];
    memset(p, 0, sizeof(p));
    snprintf(p, sizeof(p), "%s", path);
    return NtNovaGuiCtl(0, CTL_SHELL_OPEN, 0, p) != 0;
}

typedef struct { char letter; char label[64]; unsigned long long total, free; } UiDrive;   /* novaui.h's */

int UiDrives(UiDrive *out, int max)
{
    DWORD map = GetLogicalDrives();
    int n = 0;
    for (int l = 2; l < 26 && n < max; l++) {              /* C: to Z: */
        if (!(map >> l & 1)) continue;
        WCHAR root[4] = { (WCHAR)('A' + l), ':', '\\', 0 }, name[64] = { 0 };
        ULARGE_INTEGER avail = { 0 }, total = { 0 }, left = { 0 };
        UiDrive *d = &out[n++];
        memset(d, 0, sizeof(*d));
        d->letter = (char)('A' + l);
        if (l > 2 && GetVolumeInformationW(root, name, 64, NULL, NULL, NULL, NULL, 0))
            WideCharToMultiByte(CP_UTF8, 0, name, -1, d->label, sizeof(d->label) - 1, NULL, NULL);
        if (GetDiskFreeSpaceExW(root, &avail, &total, &left)) { d->total = total.QuadPart; d->free = left.QuadPart; }
    }
    return n;
}

/* -----------------------------------------------------------------------
 * File operations
 * ----------------------------------------------------------------------- */
bool UiMakeDir(const char *path)
{
    WCHAR w[PATH_W];
    return wide(path, w) && CreateDirectoryW(w, NULL);
}

/* (only an empty folder: there is no Recycle Bin to get a full one back from) */
bool UiDelete(const char *path)
{
    WCHAR w[PATH_W];
    if (!wide(path, w)) return false;
    DWORD a = GetFileAttributesW(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY ? RemoveDirectoryW(w) : DeleteFileW(w));
}

bool UiMove(const char *from, const char *to)
{
    WCHAR a[PATH_W], b[PATH_W];
    return wide(from, a) && wide(to, b) && MoveFileExW(a, b, 0);
}

bool UiCopy(const char *from, const char *to)
{
    WCHAR a[PATH_W + 1], b[PATH_W + 1];                    /* (each a list that ends with an empty name) */
    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    if (!wide(from, a) || !wide(to, b)) return false;
    FileOp op = { NULL, 2 /* FO_COPY */, a, b, 0x0414 /* no confirmation, silent, no error boxes */, FALSE, NULL, NULL };
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

void *UiWatch(const char *dir)
{
    WCHAR w[PATH_W];
    if (!wide(dir, w)) return NULL;
    HANDLE h = FindFirstChangeNotificationW(w, FALSE, NOTIFY_CHANGES);
    return h == INVALID_HANDLE_VALUE ? NULL : h;
}

bool UiWatchChanged(void *watch)
{
    return watch && WaitForSingleObject(watch, 0) == WAIT_OBJECT_0 && FindNextChangeNotification(watch);
}

void UiWatchEnd(void *watch) { if (watch) FindCloseChangeNotification(watch); }

/* -----------------------------------------------------------------------
 * Files on the clipboard
 * ----------------------------------------------------------------------- */
static UINT effect_format(void) { return RegisterClipboardFormatW(L"Preferred DropEffect"); }

void UiClipSetFile(const char *path, bool cut)
{
    WCHAR w[PATH_W];
    if (!wide(path, w)) return;
    size_t n = wcslen(w);
    /* DROPFILES (20 bytes: where the names start, a point, not in the
     * frame, wide), the name, and an empty one */
    HGLOBAL f = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 20 + (n + 2) * sizeof(WCHAR));
    HGLOBAL e = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
    DWORD *d = f ? GlobalLock(f) : NULL, *eff = e ? GlobalLock(e) : NULL;
    if (d && eff) {
        d[0] = 20;
        d[4] = 1;
        memcpy((char *)d + 20, w, n * sizeof(WCHAR));
        *eff = cut ? 2 : 1;                                /* DROPEFFECT_MOVE, _COPY */
        GlobalUnlock(f);
        GlobalUnlock(e);
        if (OpenClipboard(NULL)) {
            EmptyClipboard();
            if (SetClipboardData(CF_HDROP, f)) f = NULL;   /* the clipboard's now */
            if (SetClipboardData(effect_format(), e)) e = NULL;
            CloseClipboard();
        }
    }
    if (f) GlobalFree(f);
    if (e) GlobalFree(e);
}

char (*UiClipGetFiles(int *n, bool *cut))[PATH_W]
{
    *n = 0;
    *cut = false;
    if (!OpenClipboard(NULL)) return NULL;
    char (*list)[PATH_W] = NULL;
    HANDLE h = GetClipboardData(CF_HDROP);
    UINT count = h ? DragQueryFileW(h, 0xFFFFFFFF, NULL, 0) : 0;
    if (count) list = nui_alloc((unsigned long long)count * PATH_W, 1);
    for (UINT i = 0; list && i < count; i++) {
        WCHAR w[PATH_W];
        if (DragQueryFileW(h, i, w, PATH_W) && WideCharToMultiByte(CP_UTF8, 0, w, -1, list[*n], PATH_W, NULL, NULL) > 0) ++*n;
    }
    HANDLE e = GetClipboardData(effect_format());
    const DWORD *eff = e ? GlobalLock(e) : NULL;
    if (eff) { *cut = (*eff & 2) != 0; GlobalUnlock(e); }
    CloseClipboard();
    return list;
}

bool UiClipHolds(void) { return CountClipboardFormats() > 0; }

void UiClipClear(void)
{
    if (OpenClipboard(NULL)) { EmptyClipboard(); CloseClipboard(); }
}

/* -----------------------------------------------------------------------
 * The environment programs are started with
 * ----------------------------------------------------------------------- */
#define ENV_MAX 64
static WCHAR   g_env[ENV_MAX][128];                        /* the registry's variables this process has */
static int     g_nenv;
static SRWLOCK g_env_lock = SRWLOCK_INIT;

/* NovaOS's own, whatever the registry says (as the kernel: um.c, env_from_registry) */
static bool env_own(const WCHAR *name)
{
    static const WCHAR *const own[] = { L"OS", L"PROCESSOR_ARCHITECTURE", L"NUMBER_OF_PROCESSORS", L"PATHEXT" };
    for (int i = 0; i < 4; i++) if (!_wcsicmp(name, own[i])) return true;
    return false;
}

/* One key's variables into this process; its Path into @path instead */
static void env_key(HKEY root, const WCHAR *key, WCHAR (*seen)[128], int *n, WCHAR *path, size_t cap)
{
    HKEY k;
    path[0] = 0;
    if (RegOpenKeyExW(root, key, 0, KEY_READ, &k)) return;
    WCHAR name[128], *v = nui_alloc(32767 * sizeof(WCHAR), 0), *x = nui_alloc(32767 * sizeof(WCHAR), 0);
    for (DWORD i = 0; v && x; i++) {
        DWORD nn = 128, type, nb = 32766 * sizeof(WCHAR);
        LSTATUS st = RegEnumValueW(k, i, name, &nn, NULL, &type, (BYTE *)v, &nb);
        if (st == ERROR_MORE_DATA) continue;
        if (st) break;
        if ((type != REG_SZ && type != REG_EXPAND_SZ) || !name[0] || wcschr(name, '=') || env_own(name)) continue;
        v[nb / sizeof(WCHAR)] = 0;
        const WCHAR *val = v;
        if (type == REG_EXPAND_SZ && ExpandEnvironmentStringsW(v, x, 32767)) val = x;
        if (!_wcsicmp(name, L"Path")) { if (wcslen(val) < cap) wcscpy(path, val); continue; }
        SetEnvironmentVariableW(name, val);
        if (*n < ENV_MAX) wcscpy(seen[(*n)++], name);
    }
    nui_release(v);
    nui_release(x);
    RegCloseKey(k);
}

/* This process's variables as the registry has them now (the system's,
 * then the user's), for a program that runs for long and starts others:
 * one just installed is on the Path then, as from Windows' Explorer */
void UiFreshEnvironment(void)
{
    static WCHAR seen[ENV_MAX][128], sys[8192], user[8192], both[16386];
    int n = 0;
    AcquireSRWLockExclusive(&g_env_lock);
    env_key(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment", seen, &n, sys, 8192);
    env_key(HKEY_CURRENT_USER, L"Environment", seen, &n, user, 8192);
    if (sys[0]) {
        swprintf(both, 16386, L"%ls%ls%ls", sys, user[0] ? L";" : L"", user);
        SetEnvironmentVariableW(L"Path", both);
    }
    for (int i = 0; i < g_nenv; i++) {                     /* (deleted since: TEMP and TMP stay as they were) */
        bool still = !_wcsicmp(g_env[i], L"TEMP") || !_wcsicmp(g_env[i], L"TMP");
        for (int j = 0; j < n && !still; j++) still = !_wcsicmp(g_env[i], seen[j]);
        if (!still) SetEnvironmentVariableW(g_env[i], NULL);
    }
    memcpy(g_env, seen, sizeof(seen));
    g_nenv = n;
    ReleaseSRWLockExclusive(&g_env_lock);
}
