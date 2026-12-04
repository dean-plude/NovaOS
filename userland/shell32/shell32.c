/*
 * shell32.dll — the shell's API for programs: known folders, command-line
 * splitting, ShellExecute, file operations, item ID lists and a few
 * desktop hooks.
 *
 * Folders: the user's folders are the top-level ones on drive C:
 * (C:\Documents, C:\Downloads, C:\Pictures, ...), per-application data
 * lives under C:\AppData and C:\ProgramData, programs under C:\Programs.
 * An item ID list here is one item holding a full path (UTF-16).
 */

#define NOVA_BUILD_SHELL32
#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <commctrl.h>
#include <shellapi.h>
#include "recycle_namespace.h"
#include "../../include/nova_gui_appbar.h"
#include <winternl.h>

#define S_OK_          ((HRESULT)0)
#define S_FALSE_       ((HRESULT)1)
#define E_FAIL_        ((HRESULT)0x80004005L)
#define E_INVALIDARG_  ((HRESULT)0x80070057L)
#define E_OUTOFMEMORY_ ((HRESULT)0x8007000EL)
#define E_NOTIMPL_     ((HRESULT)0x80004001L)
#define HR_WIN32(e)    ((HRESULT)(0x80070000L | (e)))

/* FOLDERID_RecycleBinFolder is not present in every SDK header we target. */
static const GUID FOLDERID_RecycleBinFolder_ = {
    0xB7534046, 0x3ECB, 0x4C18, { 0xBE, 0x4E, 0x64, 0xCD, 0x4C, 0xB7, 0xD6, 0xAC }
};

static BOOL is_recycle_bin_folder_id(REFGUID id)
{
    if (!id) return FALSE;
    const BYTE *a = (const BYTE *)id, *b = (const BYTE *)&FOLDERID_RecycleBinFolder_;
    for (SIZE_T i = 0; i < sizeof(GUID); ++i) if (a[i] != b[i]) return FALSE;
    return TRUE;
}

static int wlen(const WCHAR *s) { int n = 0; if (s) while (s[n]) n++; return n; }
static void wcopy(WCHAR *d, const WCHAR *s) { while ((*d++ = *s++)) ; }
static int u2w(const char *s, WCHAR *w, int cap) { int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap); return n > 0 ? n - 1 : 0; }
static int w2a(const WCHAR *w, char *a, int cap) { int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, a, cap, 0, 0); return n > 0 ? n - 1 : 0; }

/* -----------------------------------------------------------------------
 * Known folders
 * ----------------------------------------------------------------------- */
typedef struct { GUID id; int csidl; const char *path; BOOL create; } Folder;

#define G(a, b, c, d0, d1, d2, d3, d4, d5, d6, d7) { a, b, c, { d0, d1, d2, d3, d4, d5, d6, d7 } }
static const Folder g_folders[] = {
    { G(0xB4BFCC3A, 0xDB2C, 0x424C, 0xB0, 0x29, 0x7F, 0xE9, 0x9A, 0x87, 0xC6, 0x41), 0x10, "C:\\Desktop", TRUE },          /* Desktop */
    { G(0xFDD39AD0, 0x238F, 0x46AF, 0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7), 0x05, "C:\\Documents", TRUE },        /* Documents */
    { G(0x374DE290, 0x123F, 0x4565, 0x91, 0x64, 0x39, 0xC4, 0x92, 0x5E, 0x46, 0x7B), -1,   "C:\\Downloads", TRUE },        /* Downloads */
    { G(0x33E28130, 0x4E1E, 0x4676, 0x83, 0x5A, 0x98, 0x39, 0x5C, 0x3B, 0xC3, 0xBB), 0x27, "C:\\Pictures", TRUE },         /* Pictures */
    { G(0x4BD8D571, 0x6D19, 0x48D3, 0xBE, 0x97, 0x42, 0x22, 0x20, 0x08, 0x0E, 0x43), 0x0D, "C:\\Music", TRUE },            /* Music */
    { G(0x18989B1D, 0x99B5, 0x455B, 0x84, 0x1C, 0xAB, 0x7C, 0x74, 0xE4, 0xDD, 0xFC), 0x0E, "C:\\Videos", TRUE },           /* Videos */
    { G(0x5E6C858F, 0x0E22, 0x4760, 0x9A, 0xFE, 0xEA, 0x33, 0x17, 0xB6, 0x71, 0x73), 0x28, "C:\\", FALSE },                /* Profile */
    { G(0x3EB685DB, 0x65F9, 0x4CF6, 0xA0, 0x3A, 0xE3, 0xEF, 0x65, 0x72, 0x9F, 0x3D), 0x1A, "C:\\AppData\\Roaming", TRUE }, /* RoamingAppData */
    { G(0xF1B32785, 0x6FBA, 0x4FCF, 0x9D, 0x55, 0x7B, 0x8E, 0x7F, 0x15, 0x70, 0x91), 0x1C, "C:\\AppData\\Local", TRUE },   /* LocalAppData */
    { G(0xA520A1A4, 0x1780, 0x4FF6, 0xBD, 0x18, 0x16, 0x73, 0x43, 0xC5, 0xAF, 0x16), -1,   "C:\\AppData\\LocalLow", TRUE },/* LocalAppDataLow */
    { G(0x62AB5D82, 0xFDC1, 0x4DC3, 0xA9, 0xDD, 0x07, 0x0D, 0x1D, 0x49, 0x5D, 0x97), 0x23, "C:\\ProgramData", TRUE },      /* ProgramData */
    { G(0x905E63B6, 0xC1BF, 0x494E, 0xB2, 0x9C, 0x65, 0xB7, 0x32, 0xD3, 0xD2, 0x1A), 0x26, "C:\\Programs", FALSE },        /* ProgramFiles */
    { G(0x7C5A40EF, 0xA0FB, 0x4BFC, 0x87, 0x4A, 0xC0, 0xF2, 0xE0, 0xB9, 0xFA, 0x8E), 0x2A, "C:\\Programs", FALSE },        /* ProgramFilesX86 */
    { G(0x6D809377, 0x6AF0, 0x444B, 0x89, 0x57, 0xA3, 0x77, 0x3F, 0x02, 0x20, 0x0E), -1,   "C:\\Programs", FALSE },        /* ProgramFilesX64 */
    { G(0xF7F1ED05, 0x9F6D, 0x47A2, 0xAA, 0xAE, 0x29, 0xD3, 0x17, 0xC6, 0xF0, 0x66), 0x2B, "C:\\Programs\\Common Files", TRUE },  /* ProgramFilesCommon */
    { G(0xDE974D24, 0xD9C6, 0x4D3E, 0xBF, 0x91, 0xF4, 0x45, 0x51, 0x20, 0xB9, 0x17), 0x2C, "C:\\Programs\\Common Files", TRUE },  /* ProgramFilesCommonX86 */
    { G(0x6365D5A7, 0x0F0D, 0x45E5, 0x87, 0xF6, 0x0D, 0xA5, 0x6B, 0x6A, 0x4F, 0x7D), -1,   "C:\\Programs\\Common Files", TRUE },  /* ProgramFilesCommonX64 */
    { G(0x1AC14E77, 0x02E7, 0x4E5D, 0xB7, 0x44, 0x2E, 0xB1, 0xAE, 0x51, 0x98, 0xB7), 0x25, "C:\\Windows\\System32", FALSE },/* System */
    { G(0xD65231B0, 0xB2F1, 0x4857, 0xA4, 0xCE, 0xA8, 0xE7, 0xC6, 0xEA, 0x7D, 0x27), 0x29, "C:\\Windows\\System32", FALSE },/* SystemX86 */
    { G(0xF38BF404, 0x1D43, 0x42F2, 0x93, 0x05, 0x67, 0xDE, 0x0B, 0x28, 0xFC, 0x23), 0x24, "C:\\Windows", FALSE },         /* Windows */
    { G(0xFD228CB7, 0xAE11, 0x4AE3, 0x86, 0x4C, 0x16, 0xF3, 0x91, 0x0A, 0xB8, 0xFE), 0x14, "C:\\Windows\\Fonts", TRUE },   /* Fonts */
    { G(0x0762D272, 0xC50A, 0x4BB0, 0xA3, 0x82, 0x69, 0x7D, 0xCD, 0x72, 0x9B, 0x80), -1,   "C:\\", FALSE },                /* UserProfiles */
    { G(0xDFDF76A2, 0xC82A, 0x4D63, 0x90, 0x6A, 0x56, 0x44, 0xAC, 0x45, 0x73, 0x85), -1,   "C:\\", FALSE },                /* Public */
    { G(0xED4824AF, 0xDCE4, 0x45A8, 0x81, 0xE2, 0xFC, 0x79, 0x65, 0x08, 0x36, 0x34), 0x2E, "C:\\Documents", TRUE },        /* PublicDocuments */
    { G(0x8983036C, 0x27C0, 0x404B, 0x8F, 0x08, 0x10, 0x2D, 0x10, 0xDC, 0xFD, 0x74), 0x09, "C:\\AppData\\Roaming\\SendTo", TRUE },
    { G(0x625B53C3, 0xAB48, 0x4EC1, 0xBA, 0x1F, 0xA1, 0xEF, 0x41, 0x46, 0xFC, 0x19), 0x0B, "C:\\AppData\\Roaming\\Start Menu", TRUE },
    { G(0xA77F5D77, 0x2E2B, 0x44C3, 0xA6, 0xA2, 0xAB, 0xA6, 0x01, 0x05, 0x4A, 0x51), 0x02, "C:\\AppData\\Roaming\\Start Menu\\Programs", TRUE },
    { G(0xB97D20BB, 0xF46A, 0x4C97, 0xBA, 0x10, 0x5E, 0x36, 0x08, 0x43, 0x08, 0x54), 0x07, "C:\\AppData\\Roaming\\Start Menu\\Programs\\Startup", TRUE },
    { G(0xAE50C081, 0xEBD2, 0x438A, 0x86, 0x55, 0x8A, 0x09, 0x2E, 0x34, 0x98, 0x7A), 0x08, "C:\\AppData\\Roaming\\Recent", TRUE },
    { G(0xA63293E8, 0x664E, 0x48DB, 0xA0, 0x79, 0xDF, 0x75, 0x9E, 0x05, 0x09, 0xF7), 0x15, "C:\\AppData\\Roaming\\Templates", TRUE },
    { G(0x1777F761, 0x68AD, 0x4D8A, 0x87, 0xBD, 0x30, 0xB7, 0x59, 0xFA, 0x33, 0xDD), 0x06, "C:\\Favorites", TRUE },         /* Favorites */
    { G(0x4C5C32FF, 0xBB9D, 0x43B0, 0xB5, 0xB4, 0x2D, 0x72, 0xE5, 0x4E, 0xAA, 0xA4), -1,   "C:\\Documents\\Saved Games", TRUE },
    { G(0x56784854, 0xC6CB, 0x462B, 0x81, 0x69, 0x88, 0xE3, 0x50, 0xAC, 0xB8, 0x82), -1,   "C:\\Contacts", TRUE },
    { G(0xB7BEDE81, 0xDF94, 0x4682, 0xA7, 0xD8, 0x57, 0xA5, 0x26, 0x20, 0xB8, 0x6F), -1,   "C:\\Pictures\\Screenshots", TRUE },
};

static int guid_eq(const GUID *a, const GUID *b)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    for (int i = 0; i < 16; i++) if (x[i] != y[i]) return 0;
    return 1;
}

/* mkdir -p */
static BOOL create_dirs(const WCHAR *path)
{
    WCHAR tmp[MAX_PATH];
    int n = wlen(path);
    if (n >= MAX_PATH) return FALSE;
    wcopy(tmp, path);
    for (int i = 3; i <= n; i++) {
        if (tmp[i] == '\\' || tmp[i] == '/' || !tmp[i]) {
            WCHAR save = tmp[i];
            tmp[i] = 0;
            if (GetFileAttributesW(tmp) == INVALID_FILE_ATTRIBUTES && !CreateDirectoryW(tmp, 0)) return FALSE;
            tmp[i] = save;
        }
    }
    return TRUE;
}

static const Folder *folder_by_csidl(int csidl)
{
    csidl &= 0xFF;
    if (csidl == 0) csidl = 0x10;                       /* CSIDL_DESKTOP: the desktop folder */
    if (csidl == 0x19) csidl = 0x10;                    /* COMMON_DESKTOPDIRECTORY */
    if (csidl == 0x16) csidl = 0x0B;                    /* COMMON_STARTMENU */
    if (csidl == 0x17) csidl = 0x02;                    /* COMMON_PROGRAMS */
    if (csidl == 0x18) csidl = 0x07;                    /* COMMON_STARTUP */
    for (unsigned i = 0; i < sizeof(g_folders) / sizeof(g_folders[0]); i++)
        if (g_folders[i].csidl == csidl) return &g_folders[i];
    return 0;
}

static HRESULT folder_path(const Folder *f, BOOL create, WCHAR *out)
{
    if (f->csidl == CSIDL_RECENT) {
        /* APPDATA is set from the launching account's profile. Keep Recent
         * in that profile even when another account owns the legacy C: tree. */
        DWORD length = GetEnvironmentVariableW(L"APPDATA", out, MAX_PATH);
        static const WCHAR suffix[] = L"\\Recent";
        if (length < 3 || length > MAX_PATH - sizeof(suffix) / sizeof(*suffix) ||
            out[1] != L':' || out[2] != L'\\') return E_FAIL_;
        if (out[length - 1] == L'\\') --length;
        wcopy(out + length, suffix);
    } else {
        u2w(f->path, out, MAX_PATH);
    }
    if ((create || f->create) && GetFileAttributesW(out) == INVALID_FILE_ATTRIBUTES && !create_dirs(out))
        return HR_WIN32(GetLastError());
    return S_OK_;
}

SHSTDAPI_(HRESULT) SHGetKnownFolderPath(REFGUID id, DWORD flags, HANDLE token, LPWSTR *out)
{
    (void)token;
    *out = 0;
    for (unsigned i = 0; i < sizeof(g_folders) / sizeof(g_folders[0]); i++) {
        if (!guid_eq(&g_folders[i].id, id)) continue;
        WCHAR p[MAX_PATH];
        HRESULT hr = folder_path(&g_folders[i], (flags & 0x8000 /* KF_FLAG_CREATE */) != 0, p);
        if (hr) return hr;
        *out = LocalAlloc(0, 2 * ((SIZE_T)wlen(p) + 1));    /* freed with CoTaskMemFree (the same heap) */
        if (!*out) return E_OUTOFMEMORY_;
        wcopy(*out, p);
        return S_OK_;
    }
    return HR_WIN32(2);                                     /* E_FILENOTFOUND: unknown folder */
}

SHSTDAPI_(HRESULT) SHGetFolderPathW(HWND hwnd, int csidl, HANDLE token, DWORD flags, LPWSTR path)
{
    (void)hwnd; (void)token; (void)flags;
    const Folder *f = folder_by_csidl(csidl);
    if (!f) { path[0] = 0; return E_INVALIDARG_; }
    return folder_path(f, (csidl & 0x8000) != 0, path);
}

SHSTDAPI_(HRESULT) SHGetFolderPathA(HWND hwnd, int csidl, HANDLE token, DWORD flags, LPSTR path)
{
    WCHAR w[MAX_PATH];
    HRESULT hr = SHGetFolderPathW(hwnd, csidl, token, flags, w);
    if (hr) { path[0] = 0; return hr; }
    w2a(w, path, MAX_PATH);
    return S_OK_;
}

SHSTDAPI_(HRESULT) SHGetFolderPathAndSubDirW(HWND hwnd, int csidl, HANDLE token, DWORD flags, LPCWSTR sub, LPWSTR path)
{
    HRESULT hr = SHGetFolderPathW(hwnd, csidl, token, flags, path);
    if (hr || !sub) return hr;
    int n = wlen(path);
    if (n + wlen(sub) + 2 >= MAX_PATH) return E_INVALIDARG_;
    if (n && path[n - 1] != '\\') path[n++] = '\\';
    wcopy(path + n, sub);
    if ((csidl & 0x8000) && !create_dirs(path)) return HR_WIN32(GetLastError());
    return S_OK_;
}

SHSTDAPI_(BOOL) SHGetSpecialFolderPathW(HWND hwnd, LPWSTR path, int csidl, BOOL create)
{
    return SHGetFolderPathW(hwnd, csidl | (create ? 0x8000 : 0), 0, 0, path) == S_OK_;
}

SHSTDAPI_(BOOL) SHGetSpecialFolderPathA(HWND hwnd, LPSTR path, int csidl, BOOL create)
{
    return SHGetFolderPathA(hwnd, csidl | (create ? 0x8000 : 0), 0, 0, path) == S_OK_;
}

SHSTDAPI_(HRESULT) SHSetKnownFolderPath(REFGUID id, DWORD flags, HANDLE token, LPCWSTR path)
{
    (void)id; (void)flags; (void)token; (void)path;
    return HR_WIN32(ERROR_ACCESS_DENIED);                   /* the folders are fixed */
}

/* -----------------------------------------------------------------------
 * Item ID lists: one item, the full path
 * ----------------------------------------------------------------------- */
typedef struct { WORD cb; BYTE abID[1]; } SHITEMID;
typedef struct { SHITEMID mkid; } ITEMIDLIST, *LPITEMIDLIST;
typedef const ITEMIDLIST *LPCITEMIDLIST;

LPITEMIDLIST sh_pidl_from_path(const WCHAR *path)       /* (folder.c's items too) */
{
    int n = wlen(path);
    WORD cb = (WORD)(2 + 2 * (n + 1));
    BYTE *p = LocalAlloc(LMEM_ZEROINIT, (SIZE_T)cb + 2);
    if (!p) return 0;
    *(WORD *)p = cb;
    for (int i = 0; i <= n; i++) ((WCHAR *)(p + 2))[i] = path[i];
    return (LPITEMIDLIST)p;
}

SHSTDAPI_(UINT) ILGetSize(LPCITEMIDLIST pidl)
{
    if (!pidl) return 0;
    UINT n = 0;
    const BYTE *p = (const BYTE *)pidl;
    while (*(const WORD *)(p + n)) n += *(const WORD *)(p + n);
    return n + 2;
}

SHSTDAPI_(void) ILFree(LPITEMIDLIST pidl) { if (pidl) LocalFree(pidl); }

SHSTDAPI_(LPITEMIDLIST) ILClone(LPCITEMIDLIST pidl)
{
    UINT n = ILGetSize(pidl);
    if (!n) return 0;
    BYTE *c = LocalAlloc(0, n);
    if (c) for (UINT i = 0; i < n; i++) c[i] = ((const BYTE *)pidl)[i];
    return (LPITEMIDLIST)c;
}

SHSTDAPI_(LPITEMIDLIST) ILCreateFromPathW(LPCWSTR path)
{
    WCHAR full[MAX_PATH];
    if (!GetFullPathNameW(path, MAX_PATH, full, 0)) return 0;
    return sh_pidl_from_path(full);
}

SHSTDAPI_(LPITEMIDLIST) ILCreateFromPathA(LPCSTR path)
{
    WCHAR w[MAX_PATH];
    u2w(path, w, MAX_PATH);
    return ILCreateFromPathW(w);
}

SHSTDAPI_(BOOL) SHGetPathFromIDListW(LPCITEMIDLIST pidl, LPWSTR path)
{
    if (!path) return FALSE;
    BOOL recycle_marker = pidl && pidl->mkid.cb >= 4 &&
                          (pidl->mkid.abID[0] == SHELL32_RECYCLE_PIDL_ROOT ||
                           pidl->mkid.abID[0] == SHELL32_RECYCLE_PIDL_ENTRY);
    if (recycle_marker || Shell32RecycleIsPidl(pidl)) { path[0] = 0; return FALSE; }
    if (!pidl || !pidl->mkid.cb) { path[0] = 0; return FALSE; }
    /* a folder's list followed by a child's (both full paths): the child */
    while (*(const WORD *)((const BYTE *)pidl + pidl->mkid.cb)) pidl = (LPCITEMIDLIST)((const BYTE *)pidl + pidl->mkid.cb);
    const WCHAR *s = (const WCHAR *)pidl->mkid.abID;
    int n = wlen(s);
    if (n >= MAX_PATH) { path[0] = 0; return FALSE; }
    wcopy(path, s);
    return TRUE;
}

SHSTDAPI_(BOOL) SHGetPathFromIDListA(LPCITEMIDLIST pidl, LPSTR path)
{
    WCHAR w[MAX_PATH];
    if (!SHGetPathFromIDListW(pidl, w)) { path[0] = 0; return FALSE; }
    w2a(w, path, MAX_PATH);
    return TRUE;
}

SHSTDAPI_(BOOL) SHGetPathFromIDListEx(LPCITEMIDLIST pidl, LPWSTR path, DWORD n, int opts)
{
    (void)opts;
    WCHAR w[MAX_PATH];
    if (!SHGetPathFromIDListW(pidl, w) || (DWORD)wlen(w) >= n) return FALSE;
    wcopy(path, w);
    return TRUE;
}

SHSTDAPI_(HRESULT) SHGetFolderLocation(HWND hwnd, int csidl, HANDLE token, DWORD flags, LPITEMIDLIST *out)
{
    WCHAR p[MAX_PATH];
    HRESULT hr = SHGetFolderPathW(hwnd, csidl, token, flags, p);
    if (hr) { *out = 0; return hr; }
    *out = sh_pidl_from_path(p);
    return *out ? S_OK_ : E_OUTOFMEMORY_;
}

SHSTDAPI_(HRESULT) SHGetSpecialFolderLocation(HWND hwnd, int csidl, LPITEMIDLIST *out)
{
    if (!out) return E_INVALIDARG_;
    *out = NULL;
    if (csidl == 0x000a) { /* CSIDL_BITBUCKET */
        *out = Shell32RecycleRootPidl();
        return *out ? S_OK_ : E_OUTOFMEMORY_;
    }
    return SHGetFolderLocation(hwnd, csidl, 0, 0, out);
}

SHSTDAPI_(HRESULT) SHGetKnownFolderIDList(REFGUID id, DWORD flags, HANDLE token, LPITEMIDLIST *out)
{
    if (!out) return E_INVALIDARG_;
    *out = NULL;
    if (is_recycle_bin_folder_id(id)) {
        *out = Shell32RecycleRootPidl();
        return *out ? S_OK_ : E_OUTOFMEMORY_;
    }
    LPWSTR p;
    HRESULT hr = SHGetKnownFolderPath(id, flags, token, &p);
    if (hr) { *out = 0; return hr; }
    *out = sh_pidl_from_path(p);
    LocalFree(p);
    return *out ? S_OK_ : E_OUTOFMEMORY_;
}

SHSTDAPI_(HRESULT) SHParseDisplayName(LPCWSTR name, void *bc, LPITEMIDLIST *out, DWORD in, DWORD *attrs)
{
    (void)bc; (void)in;
    if (!name || !out) return E_INVALIDARG_;
    *out = 0;
    if (attrs) *attrs = 0;
    HRESULT recycle = Shell32RecycleParseDisplayName(name, (void **)out);
    if (recycle != S_FALSE_) return recycle;
    if (GetFileAttributesW(name) == INVALID_FILE_ATTRIBUTES) { *out = 0; return HR_WIN32(GetLastError()); }
    *out = ILCreateFromPathW(name);
    return *out ? S_OK_ : E_OUTOFMEMORY_;
}

/* SHBrowseForFolder: browse.c */

/* -----------------------------------------------------------------------
 * Command lines
 * ----------------------------------------------------------------------- */
/* Split like the C runtime: quotes group, backslashes escape quotes */
SHSTDAPI_(LPWSTR *) CommandLineToArgvW(LPCWSTR cmd, int *argc)
{
    if (!argc) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    WCHAR self[MAX_PATH];
    if (!cmd || !*cmd) {                                    /* the program's own path */
        GetModuleFileNameW(0, self, MAX_PATH);
        cmd = self;
    }
    int len = wlen(cmd), count = 0;
    /* worst case: every character its own argument */
    SIZE_T size = sizeof(LPWSTR) * ((SIZE_T)len + 2) + 2 * ((SIZE_T)len + 2) * 2;
    LPWSTR *argv = LocalAlloc(0, size);
    if (!argv) return 0;
    WCHAR *buf = (WCHAR *)(argv + len + 2);
    const WCHAR *p = cmd;
    /* the program name: up to the next space, quotes toggle, no escapes */
    argv[count++] = buf;
    BOOL q = FALSE;
    while (*p && (q || (*p != ' ' && *p != '\t'))) { if (*p == '"') q = !q; else *buf++ = *p; p++; }
    *buf++ = 0;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        argv[count++] = buf;
        q = FALSE;
        while (*p && (q || (*p != ' ' && *p != '\t'))) {
            int bs = 0;
            while (*p == '\\') { bs++; p++; }
            if (*p == '"') {
                for (int i = 0; i < bs / 2; i++) *buf++ = '\\';
                if (bs & 1) { *buf++ = '"'; p++; }
                else if (q && p[1] == '"') { *buf++ = '"'; p += 2; }
                else { q = !q; p++; }
            } else {
                for (int i = 0; i < bs; i++) *buf++ = '\\';
                if (*p && (q || (*p != ' ' && *p != '\t'))) *buf++ = *p++;
            }
        }
        *buf++ = 0;
    }
    argv[count] = 0;
    *argc = count;
    return argv;
}

/* -----------------------------------------------------------------------
 * ShellExecute
 * ----------------------------------------------------------------------- */
static int ends_with(const WCHAR *s, const char *suffix)
{
    int n = wlen(s), k = 0;
    while (suffix[k]) k++;
    if (n < k) return 0;
    for (int i = 0; i < k; i++) {
        WCHAR c = s[n - k + i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != (WCHAR)suffix[i]) return 0;
    }
    return 1;
}

static int starts_with(const WCHAR *s, const char *prefix)
{
    for (; *prefix; s++, prefix++) {
        WCHAR c = *s;
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != (WCHAR)*prefix) return 0;
    }
    return 1;
}

NTSYSAPI NTSTATUS NTAPI NtOpenProcessToken(HANDLE p, ACCESS_MASK access, PHANDLE token);
NTSYSAPI NTSTATUS NTAPI NtQueryInformationToken(HANDLE t, ULONG cls, PVOID buf, ULONG n, PULONG ret);
BOOL shell_link_command(LPCWSTR file, LPWSTR target, LPWSTR args, int args_capacity, LPWSTR directory);

/* The calling process's token's TOKEN_INFORMATION_CLASS @cls as a DWORD
 * (TokenElevationType 18, TokenElevation 20), or @dflt */
static DWORD token_dword(ULONG cls, DWORD dflt)
{
    HANDLE t;
    DWORD v = dflt;
    ULONG n;
    if (NtOpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t) < 0) return dflt;
    if (NtQueryInformationToken(t, cls, &v, sizeof(v), &n) < 0) v = dflt;
    NtClose(t);
    return v;
}

static int append_quoted(WCHAR *line, int offset, int capacity, LPCWSTR argument)
{
    if (offset + 2 >= capacity) return -1;
    line[offset++] = L'"';
    while (*argument) {
        int slashes = 0;
        while (*argument == L'\\') { ++slashes; ++argument; }
        if (!*argument || *argument == L'"') slashes *= 2;
        if (*argument == L'"') ++slashes;
        if (slashes >= capacity - offset - 2) return -1;
        while (slashes-- > 0) line[offset++] = L'\\';
        if (*argument) line[offset++] = *argument++;
    }
    line[offset++] = L'"';
    line[offset] = 0;
    return offset;
}

/* Run @file (a program, or a web address in the browser); 0, an SE_ERR_*
 * code, or ERROR_CANCELLED (No at UAC's prompt).
 * The "runas" verb runs it as administrator, as Windows' AppInfo service
 * does: started suspended, the kernel asks UAC's consent prompt (Yes from
 * an administrator, an administrator's password from a standard user)
 * and gives it the elevated token; No ends it (ERROR_CANCELLED). */
static int execute(LPCWSTR verb, LPCWSTR file, LPCWSTR params, LPCWSTR dir, HANDLE *proc)
{
    WCHAR cmd[2048], prog[MAX_PATH];
    WCHAR target[MAX_PATH], link_args[1800], link_dir[MAX_PATH];
    WCHAR absolute[MAX_PATH];
    WCHAR package_command[2 * MAX_PATH + 80];
    LPCWSTR argument = NULL, option = NULL;
    BOOL install = FALSE;
    BOOL linked = ends_with(file, ".lnk");
    if (linked) {
        if (!shell_link_command(file, target, link_args, 1800, link_dir) || ends_with(target, ".lnk"))
            return 2;                                             /* SE_ERR_FNF */
        if (params && *params) {
            unsigned used = wlen(link_args), extra = wlen(params);
            if (extra >= 1799 - used) return 5;                    /* SE_ERR_ACCESSDENIED */
            if (used) link_args[used++] = L' ';
            wcopy(link_args + used, params);
        }
        file = target;
        params = link_args;
        if (link_dir[0]) dir = link_dir;
    }
    int o = 0;
    BOOL settings = starts_with(file, "ms-settings:");
    DWORD attributes = settings ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(file);
    BOOL browser = starts_with(file, "http://") || starts_with(file, "https://") ||
                   ((ends_with(file, ".html") || ends_with(file, ".htm")) &&
                    attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY));
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        DWORD length = GetFullPathNameW(file, MAX_PATH, absolute, NULL);
        if (!length || length >= MAX_PATH) return 31;
        file = absolute;
    }
    if (settings) {
        wcopy(prog, L"C:\\Windows\\System32\\settings.exe");
        argument = file;
    } else if (browser) {
        u2w("C:\\Programs\\Mozilla Firefox\\core\\firefox.exe", prog, MAX_PATH);
        if (GetFileAttributesW(prog) == INVALID_FILE_ATTRIBUTES)
            u2w("C:\\Programs\\NetSurf\\netsurf.exe", prog, MAX_PATH);
        if (GetFileAttributesW(prog) == INVALID_FILE_ATTRIBUTES) return 31;   /* SE_ERR_NOASSOC */
        for (LPCWSTR p = file; *p; ++p) if (*p == L'"') return 31;
        argument = file;
    } else if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        wcopy(prog, L"C:\\Windows\\System32\\fileexplorer.exe");
        argument = file;
    } else if (ends_with(file, ".exe") || ends_with(file, ".com") || attributes == INVALID_FILE_ATTRIBUTES) {
        if (wlen(file) >= MAX_PATH) return 2;
        wcopy(prog, file);                                  /* a program (searched like CreateProcess) */
    } else if ((verb && !lstrcmpiW(verb, L"edit")) || ends_with(file, ".txt") || ends_with(file, ".md") || ends_with(file, ".log") ||
               ends_with(file, ".ini") || ends_with(file, ".c") || ends_with(file, ".h")) {
        wcopy(prog, L"C:\\Windows\\System32\\notepad.exe");
        argument = file;
    } else if (ends_with(file, ".png") || ends_with(file, ".ico") || ends_with(file, ".cur")) {
        wcopy(prog, L"C:\\Windows\\System32\\photos.exe");
        argument = file;
    } else if (ends_with(file, ".zip")) {
        wcopy(prog, L"C:\\Windows\\System32\\zip.exe");
        argument = file;
    } else if (ends_with(file, ".msi")) {
        wcopy(prog, L"C:\\Windows\\System32\\msiexec.exe");
        argument = file;
        option = L" /i";
        install = TRUE;
    } else if (ends_with(file, ".appx") || ends_with(file, ".msix")) {
        wcopy(prog, L"C:\\Windows\\System32\\terminal.exe");
        wcopy(package_command, L"C:\\Windows\\System32\\appx.exe install ");
        if (append_quoted(package_command, wlen(package_command), sizeof(package_command) / sizeof(WCHAR), file) < 0)
            return 31;
        argument = package_command;
        option = L" --command";
        install = TRUE;
    } else {
        return 31;                                          /* documents: no associations are registered */
    }
    cmd[o++] = '"';
    for (const WCHAR *c = prog; *c && o < 1500; c++) cmd[o++] = *c;
    cmd[o++] = '"';
    if (argument) {
        if (option) {
            wcopy(cmd + o, option);
            o += wlen(option);
        }
        cmd[o++] = ' ';
        o = append_quoted(cmd, o, sizeof(cmd) / sizeof(WCHAR), argument);
        if (o < 0) return 31;
    } else if (params && *params) {
        cmd[o++] = ' ';
        if (linked && wlen(params) > 2040 - o) return 5;
        for (const WCHAR *c = params; *c && o < 2040; c++) cmd[o++] = *c;
    }
    cmd[o] = 0;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    for (unsigned i = 0; i < sizeof(si); i++) ((BYTE *)&si)[i] = 0;
    si.cb = sizeof(si);
    BOOL elevate = (install || (verb && !lstrcmpiW(verb, L"runas"))) && !token_dword(20 /* TokenElevation */, 0);
    if (!CreateProcessW(0, cmd, 0, 0, FALSE, elevate ? CREATE_SUSPENDED : 0, 0, dir, &si, &pi)) {
        DWORD e = GetLastError();
        if (e == ERROR_ELEVATION_REQUIRED) return ERROR_CANCELLED;   /* (No at the prompt its manifest raised) */
        return e == ERROR_FILE_NOT_FOUND ? 2 : e == ERROR_PATH_NOT_FOUND ? 3 : e == ERROR_NOT_ENOUGH_MEMORY ? 8 : 5;
    }
    if (elevate) {
        NTSTATUS st = NtNovaAccount(NOVA_ACCOUNT_ELEVATE, pi.hProcess, 0, 0, 0, 0);
        if (st < 0) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return st == (NTSTATUS)0xC0000120 /* STATUS_CANCELLED */ ? ERROR_CANCELLED : 5;
        }
        ResumeThread(pi.hThread);
    }
    if (pi.hThread) CloseHandle(pi.hThread);
    if (proc) *proc = pi.hProcess;
    else CloseHandle(pi.hProcess);
    return 0;
}

SHSTDAPI_(HINSTANCE) ShellExecuteW(HWND hwnd, LPCWSTR verb, LPCWSTR file, LPCWSTR params, LPCWSTR dir, INT show)
{
    (void)hwnd; (void)show;
    int e = execute(verb, file, params, dir, 0);
    if (e == ERROR_CANCELLED) e = 5;                        /* SE_ERR_ACCESSDENIED, as Windows */
    return (HINSTANCE)(ULONG_PTR)(e ? e : 42);
}

SHSTDAPI_(HINSTANCE) ShellExecuteA(HWND hwnd, LPCSTR verb, LPCSTR file, LPCSTR params, LPCSTR dir, INT show)
{
    WCHAR v[32], f[MAX_PATH], p[1024], d[MAX_PATH];
    if (verb) u2w(verb, v, 32);
    u2w(file, f, MAX_PATH);
    if (params) u2w(params, p, 1024);
    if (dir) u2w(dir, d, MAX_PATH);
    return ShellExecuteW(hwnd, verb ? v : 0, f, params ? p : 0, dir ? d : 0, show);
}

SHSTDAPI_(BOOL) ShellExecuteExW(SHELLEXECUTEINFOW *info)
{
    WCHAR path[MAX_PATH];
    LPCWSTR file = info->lpFile;
    if ((info->fMask & SEE_MASK_IDLIST) && info->lpIDList && SHGetPathFromIDListW(info->lpIDList, path)) file = path;
    HANDLE proc = 0;
    int e = execute(info->lpVerb, file ? file : (const WCHAR[]){ 0 }, info->lpParameters, info->lpDirectory, &proc);
    info->hInstApp = (HINSTANCE)(ULONG_PTR)(e == ERROR_CANCELLED ? 5 : e ? e : 42);
    if (e) {
        SetLastError(e == 31 ? ERROR_NO_ASSOCIATION : e == 2 ? ERROR_FILE_NOT_FOUND : e == 3 ? ERROR_PATH_NOT_FOUND :
                     e == ERROR_CANCELLED ? ERROR_CANCELLED : ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (info->fMask & SEE_MASK_NOCLOSEPROCESS) info->hProcess = proc;
    else if (proc) CloseHandle(proc);
    return TRUE;
}

SHSTDAPI_(HINSTANCE) FindExecutableW(LPCWSTR file, LPCWSTR dir, LPWSTR out)
{
    (void)dir;
    if (ends_with(file, ".exe") && GetFileAttributesW(file) != INVALID_FILE_ATTRIBUTES) { wcopy(out, file); return (HINSTANCE)42; }
    out[0] = 0;
    return (HINSTANCE)31;
}

/* -----------------------------------------------------------------------
 * File operations
 * ----------------------------------------------------------------------- */
SHSTDAPI_(int) SHCreateDirectoryExW(HWND hwnd, LPCWSTR path, LPSECURITY_ATTRIBUTES sa)
{
    (void)hwnd; (void)sa;
    WCHAR full[MAX_PATH];
    if (!GetFullPathNameW(path, MAX_PATH, full, 0)) return 161 /* ERROR_BAD_PATHNAME */;
    if (GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES) return ERROR_ALREADY_EXISTS;
    return create_dirs(full) ? ERROR_SUCCESS : (int)GetLastError();
}

SHSTDAPI_(int) SHCreateDirectoryExA(HWND hwnd, LPCSTR path, LPSECURITY_ATTRIBUTES sa)
{
    WCHAR w[MAX_PATH];
    u2w(path, w, MAX_PATH);
    return SHCreateDirectoryExW(hwnd, w, sa);
}

SHSTDAPI_(int) SHCreateDirectory(HWND hwnd, LPCWSTR path) { return SHCreateDirectoryExW(hwnd, path, 0); }

static BOOL delete_tree(const WCHAR *path, BOOL recursive)
{
    DWORD a = GetFileAttributesW(path);
    if (a == INVALID_FILE_ATTRIBUTES) return FALSE;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) return DeleteFileW(path);
    /* A directory reparse point is a leaf for deletion.  Following it would
       recurse into a target outside the requested tree. */
    if (a & FILE_ATTRIBUTE_REPARSE_POINT) return RemoveDirectoryW(path);
    WCHAR pat[MAX_PATH + 4];
    int n = wlen(path);
    if (n > MAX_PATH - 3) return FALSE;
    wcopy(pat, path);
    pat[n] = '\\'; pat[n + 1] = '*'; pat[n + 2] = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_NO_MORE_FILES) return FALSE;
    } else {
        BOOL ok = TRUE;
        do {
            if (fd.cFileName[0] == '.' && (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2]))) continue;
            /* FOF_NORECURSION still operates on files in this directory, but
               must leave every child directory (including reparse points)
               untouched.  RemoveDirectory below will report the remaining
               children when the requested root itself cannot be removed. */
            if (!recursive && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            WCHAR child[MAX_PATH];
            if (n + 1 + wlen(fd.cFileName) >= MAX_PATH) { ok = FALSE; continue; }
            wcopy(child, path);
            child[n] = '\\';
            wcopy(child + n + 1, fd.cFileName);
            if (!delete_tree(child, recursive)) ok = FALSE;
        } while (FindNextFileW(h, &fd));
        DWORD error = GetLastError();
        FindClose(h);
        if (!ok || error != ERROR_NO_MORE_FILES) return FALSE;
    }
    return RemoveDirectoryW(path);
}

static BOOL path_is_same_or_child(const WCHAR *parent, const WCHAR *candidate)
{
    WCHAR full_parent[MAX_PATH], full_candidate[MAX_PATH];
    DWORD parent_length = GetFullPathNameW(parent, MAX_PATH, full_parent, NULL);
    DWORD candidate_length = GetFullPathNameW(candidate, MAX_PATH, full_candidate, NULL);
    if (!parent_length || parent_length >= MAX_PATH || !candidate_length || candidate_length >= MAX_PATH)
        return FALSE;
    while (parent_length > 3 && full_parent[parent_length - 1] == L'\\')
        full_parent[--parent_length] = 0;
    if (candidate_length < parent_length ||
        CompareStringOrdinal(full_parent, (int)parent_length, full_candidate,
                             (int)parent_length, TRUE) != CSTR_EQUAL)
        return FALSE;
    return candidate_length == parent_length || full_parent[parent_length - 1] == L'\\' ||
           full_candidate[parent_length] == L'\\';
}

static BOOL rename_on_collision(const WCHAR *path, WCHAR result[MAX_PATH]);

static BOOL copy_tree(const WCHAR *from, const WCHAR *to, BOOL replace_existing,
                      BOOL rename_collision, BOOL recursive)
{
    DWORD a = GetFileAttributesW(from);
    if (a == INVALID_FILE_ATTRIBUTES) return FALSE;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        WCHAR renamed[MAX_PATH];
        if (rename_collision && GetFileAttributesW(to) != INVALID_FILE_ATTRIBUTES) {
            if (!rename_on_collision(to, renamed)) return FALSE;
            to = renamed;
        }
        return CopyFileW(from, to, !replace_existing);
    }
    /* This runtime cannot recreate a directory reparse point as a link.  Treat
       it as an unsupported leaf instead of enumerating through its target. */
    if (a & FILE_ATTRIBUTE_REPARSE_POINT) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (path_is_same_or_child(from, to)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!create_dirs(to)) return FALSE;
    WCHAR pat[MAX_PATH + 4];
    int n = wlen(from), tn = wlen(to);
    if (n > MAX_PATH - 3) return FALSE;
    wcopy(pat, from);
    pat[n] = '\\'; pat[n + 1] = '*'; pat[n + 2] = 0;
    WIN32_FIND_DATAW fd;
    BOOL ok = TRUE;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_NO_MORE_FILES;
    }
    do {
        if (fd.cFileName[0] == '.' && (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2]))) continue;
        /* Match FOF_NORECURSION: copy files from the current directory and
           leave child directories and everything beneath them alone. */
        if (!recursive && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        WCHAR s[MAX_PATH], d[MAX_PATH];
        int fl = wlen(fd.cFileName);
        if (n + 1 + fl >= MAX_PATH || tn + 1 + fl >= MAX_PATH) { ok = FALSE; continue; }
        wcopy(s, from); s[n] = '\\'; wcopy(s + n + 1, fd.cFileName);
        wcopy(d, to); d[tn] = '\\'; wcopy(d + tn + 1, fd.cFileName);
        if (!copy_tree(s, d, replace_existing, rename_collision, recursive)) ok = FALSE;
    } while (FindNextFileW(h, &fd));
    DWORD error = GetLastError();
    FindClose(h);
    return ok && error == ERROR_NO_MORE_FILES;
}

/* Return a deterministic unused sibling name for FOF_RENAMEONCOLLISION. */
static BOOL rename_on_collision(const WCHAR *path, WCHAR result[MAX_PATH])
{
    int length = wlen(path);
    if (length <= 0 || length >= MAX_PATH) return FALSE;
    int leaf = 0;
    for (int i = 0; i < length; ++i)
        if (path[i] == L'\\' || path[i] == L'/') leaf = i + 1;
    int dot = length;
    for (int i = leaf; i < length; ++i)
        if (path[i] == L'.') dot = i;
    if (dot == leaf) dot = length; /* A leading dot is part of the stem. */
    int suffix = length - dot;
    for (unsigned index = 2; index < 10000; ++index) {
        WCHAR number[16];
        int digits = wsprintfW(number, L" (%u)", index);
        if (digits <= 0 || leaf + (dot - leaf) + digits + suffix >= MAX_PATH) {
            SetLastError(ERROR_FILENAME_EXCED_RANGE);
            return FALSE;
        }
        wcopy(result, path);
        result[dot] = 0;
        wcopy(result + dot, number);
        wcopy(result + dot + digits, path + dot);
        DWORD attrs = GetFileAttributesW(result);
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            DWORD error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return TRUE;
            return FALSE;
        }
    }
    SetLastError(ERROR_FILE_EXISTS);
    return FALSE;
}

/* LuceOS keeps undoable deletes in a per-user Ring 3 store.  Each R<id>
 * directory contains payload and record.bin.  The record stores the original
 * volume root and absolute path, byte size and source attributes, allowing a
 * later Shell namespace implementation to restore the payload without
 * guessing its destination.  This is a LuceOS-private format, not Windows'
 * per-volume $Recycle.Bin format. */
#define RECYCLE_RECORD_MAGIC 0x52434C55u /* "ULCR" little-endian */
#define RECYCLE_RECORD_VERSION 1u
typedef struct {
    DWORD magic, version, volume_chars, path_chars, attributes;
    ULONGLONG bytes;
} RecycleRecord;

static BOOL recycle_append(WCHAR path[MAX_PATH], const WCHAR *part)
{
    SIZE_T length = wlen(path), part_length = wlen(part);
    BOOL separator = length && path[length - 1] != L'\\';
    if (length + separator + part_length >= MAX_PATH) {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return FALSE;
    }
    if (separator) path[length++] = L'\\';
    wcopy(path + length, part);
    return TRUE;
}

static BOOL recycle_store_root(WCHAR root[MAX_PATH], BOOL create)
{
    DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
    if (!length || length >= MAX_PATH || length < 3 || root[1] != L':' || root[2] != L'\\') {
        static const WCHAR fallback[] = L"C:\\AppData\\Local";
        wcopy(root, fallback);
    }
    while (wlen(root) > 3 && root[wlen(root) - 1] == L'\\') root[wlen(root) - 1] = 0;
    if (!recycle_append(root, L"LuceOS") || !recycle_append(root, L"Recycle.Bin")) return FALSE;
    DWORD attributes = GetFileAttributesW(root);
    if (attributes == INVALID_FILE_ATTRIBUTES && create) {
        if (!create_dirs(root)) return FALSE;
        attributes = GetFileAttributesW(root);
    }
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)
            return TRUE;
        return FALSE;
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        SetLastError(ERROR_DIRECTORY);
        return FALSE;
    }
    return TRUE;
}

static BOOL recycle_volume_root(const WCHAR *path, WCHAR volume[MAX_PATH])
{
    if (!path || !path[0]) return FALSE;
    if (((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
        path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) {
        volume[0] = path[0] >= L'a' && path[0] <= L'z' ? path[0] - (L'a' - L'A') : path[0];
        volume[1] = L':'; volume[2] = L'\\'; volume[3] = 0;
        return TRUE;
    }
    /* UNC shares need a per-volume backing store and are not implemented;
     * fail safely rather than turning an undoable delete into permanent loss. */
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

static BOOL recycle_tree_size(const WCHAR *path, ULONGLONG *bytes, unsigned depth)
{
    if (depth > 128) { SetLastError(ERROR_DIRECTORY); return FALSE; }
    DWORD attributes = GetFileAttributesW(path);
    if (attributes == INVALID_FILE_ATTRIBUTES) return FALSE;
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        WIN32_FIND_DATAW data;
        HANDLE find = FindFirstFileW(path, &data);
        if (find == INVALID_HANDLE_VALUE) return FALSE;
        FindClose(find);
        ULONGLONG size = ((ULONGLONG)data.nFileSizeHigh << 32) | data.nFileSizeLow;
        if (*bytes > ~(ULONGLONG)0 - size) { SetLastError(ERROR_INVALID_DATA); return FALSE; }
        *bytes += size;
        return TRUE;
    }
    WCHAR pattern[MAX_PATH];
    int length = wlen(path);
    if (length > MAX_PATH - 3) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
    wcopy(pattern, path);
    pattern[length] = L'\\'; pattern[length + 1] = L'*'; pattern[length + 2] = 0;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_NO_MORE_FILES;
    }
    BOOL ok = TRUE;
    do {
        if (data.cFileName[0] == L'.' && (!data.cFileName[1] ||
            (data.cFileName[1] == L'.' && !data.cFileName[2]))) continue;
        WCHAR child[MAX_PATH];
        int name_length = wlen(data.cFileName);
        if (length + name_length + 1 >= MAX_PATH) { SetLastError(ERROR_FILENAME_EXCED_RANGE); ok = FALSE; break; }
        wcopy(child, path); child[length] = L'\\'; wcopy(child + length + 1, data.cFileName);
        if (!recycle_tree_size(child, bytes, depth + 1)) { ok = FALSE; break; }
    } while (FindNextFileW(find, &data));
    DWORD error = GetLastError();
    FindClose(find);
    if (!ok) return FALSE;
    if (error != ERROR_NO_MORE_FILES) { SetLastError(error); return FALSE; }
    return TRUE;
}

static BOOL recycle_write_record(const WCHAR *record_path, const WCHAR *volume,
                                 const WCHAR *source, DWORD attributes, ULONGLONG bytes)
{
    RecycleRecord record = {
        .magic = RECYCLE_RECORD_MAGIC,
        .version = RECYCLE_RECORD_VERSION,
        .volume_chars = (DWORD)wlen(volume) + 1,
        .path_chars = (DWORD)wlen(source) + 1,
        .attributes = attributes,
        .bytes = bytes,
    };
    HANDLE file = CreateFileW(record_path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                              FILE_ATTRIBUTE_HIDDEN, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    DWORD written = 0;
    BOOL ok = WriteFile(file, &record, sizeof(record), &written, NULL) && written == sizeof(record);
    SIZE_T volume_bytes = (SIZE_T)record.volume_chars * sizeof(WCHAR);
    SIZE_T source_bytes = (SIZE_T)record.path_chars * sizeof(WCHAR);
    if (ok) ok = WriteFile(file, volume, (DWORD)volume_bytes, &written, NULL) && written == volume_bytes;
    if (ok) ok = WriteFile(file, source, (DWORD)source_bytes, &written, NULL) && written == source_bytes;
    if (!CloseHandle(file)) ok = FALSE;
    if (!ok) DeleteFileW(record_path);
    return ok;
}

static BOOL recycle_read_record(const WCHAR *entry_path, RecycleRecord *record,
                                WCHAR volume[MAX_PATH], WCHAR source[MAX_PATH])
{
    WCHAR path[MAX_PATH];
    lstrcpynW(path, entry_path, MAX_PATH);
    if (!recycle_append(path, L"record.bin")) return FALSE;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    LARGE_INTEGER size;
    DWORD read = 0;
    BOOL ok = GetFileSizeEx(file, &size) && size.QuadPart >= sizeof(*record) &&
              ReadFile(file, record, sizeof(*record), &read, NULL) && read == sizeof(*record) &&
              record->magic == RECYCLE_RECORD_MAGIC && record->version == RECYCLE_RECORD_VERSION &&
              record->volume_chars > 1 && record->volume_chars <= MAX_PATH &&
              record->path_chars > 1 && record->path_chars <= MAX_PATH &&
              size.QuadPart == (LONGLONG)(sizeof(*record) +
                                          ((SIZE_T)record->volume_chars + record->path_chars) * sizeof(WCHAR));
    if (ok) ok = ReadFile(file, volume, record->volume_chars * sizeof(WCHAR), &read, NULL) &&
                 read == record->volume_chars * sizeof(WCHAR) && volume[record->volume_chars - 1] == 0;
    if (ok) ok = ReadFile(file, source, record->path_chars * sizeof(WCHAR), &read, NULL) &&
                 read == record->path_chars * sizeof(WCHAR) && source[record->path_chars - 1] == 0;
    CloseHandle(file);
    return ok;
}

static BOOL recycle_item(const WCHAR *source)
{
    WCHAR volume[MAX_PATH], store_volume[MAX_PATH], root[MAX_PATH], entry[MAX_PATH];
    WCHAR record_path[MAX_PATH], payload[MAX_PATH];
    DWORD attributes = GetFileAttributesW(source);
    if (attributes == INVALID_FILE_ATTRIBUTES) return FALSE;
    if (!recycle_volume_root(source, volume) || !recycle_store_root(root, TRUE) ||
        !recycle_volume_root(root, store_volume)) return FALSE;
    if (path_is_same_or_child(root, source) || path_is_same_or_child(source, root)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    ULONGLONG bytes = 0;
    if (!recycle_tree_size(source, &bytes, 0)) return FALSE;

    static volatile LONG sequence;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    BOOL created = FALSE;
    for (unsigned attempt = 0; attempt < 64; ++attempt) {
        LONG serial = InterlockedIncrement(&sequence);
        WCHAR name[40];
        wsprintfW(name, L"R%08lX%08lX%08lX", now.dwHighDateTime, GetCurrentProcessId(), (DWORD)serial);
        lstrcpynW(entry, root, MAX_PATH);
        if (!recycle_append(entry, name)) return FALSE;
        if (CreateDirectoryW(entry, NULL)) { created = TRUE; break; }
        if (GetLastError() != ERROR_ALREADY_EXISTS) return FALSE;
    }
    if (!created) { SetLastError(ERROR_FILE_EXISTS); return FALSE; }
    lstrcpynW(record_path, entry, MAX_PATH);
    lstrcpynW(payload, entry, MAX_PATH);
    if (!recycle_append(record_path, L"record.bin") || !recycle_append(payload, L"payload") ||
        !recycle_write_record(record_path, volume, source, attributes, bytes)) {
        DWORD error = GetLastError();
        RemoveDirectoryW(entry);
        SetLastError(error);
        return FALSE;
    }

    DWORD source_attributes = attributes;
    BOOL moved;
    if (CompareStringOrdinal(volume, -1, store_volume, -1, TRUE) == CSTR_EQUAL) {
        /* LocalAppData is on the same volume; a same-volume rename is atomic. */
        moved = MoveFileExW(source, payload, 0);
    } else if (source_attributes & FILE_ATTRIBUTE_DIRECTORY) {
        moved = copy_tree(source, payload, FALSE, FALSE, TRUE);
        if (moved && !delete_tree(source, TRUE)) {
            /* Keep the complete stored copy and metadata if source cleanup is
             * interrupted; never roll back the only intact copy. */
            return FALSE;
        }
    } else {
        moved = CopyFileW(source, payload, TRUE);
        if (moved && !DeleteFileW(source)) {
            /* Payload remains recoverable if source removal fails. */
            SetLastError(ERROR_ACCESS_DENIED);
            return FALSE;
        }
    }
    if (moved) return TRUE;
    DWORD error = GetLastError();
    delete_tree(entry, TRUE);
    SetLastError(error);
    return FALSE;
}

static BOOL recycle_entry_paths(const WCHAR *entry, WCHAR record[MAX_PATH], WCHAR payload[MAX_PATH])
{
    if (!lstrcpynW(record, entry, MAX_PATH) || !lstrcpynW(payload, entry, MAX_PATH)) return FALSE;
    return recycle_append(record, L"record.bin") && recycle_append(payload, L"payload");
}

static BOOL recycle_read_entry(const WCHAR *entry, RecycleRecord *record,
                               WCHAR volume[MAX_PATH], WCHAR source[MAX_PATH],
                               WCHAR payload[MAX_PATH])
{
    WCHAR record_path[MAX_PATH];
    if (!recycle_entry_paths(entry, record_path, payload) ||
        !recycle_read_record(entry, record, volume, source)) return FALSE;
    DWORD entry_attributes = GetFileAttributesW(entry);
    DWORD payload_attributes = GetFileAttributesW(payload);
    return entry_attributes != INVALID_FILE_ATTRIBUTES &&
           (entry_attributes & FILE_ATTRIBUTE_DIRECTORY) &&
           !(entry_attributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
           payload_attributes != INVALID_FILE_ATTRIBUTES;
}

static BOOL recycle_filter_volume(LPCWSTR root, WCHAR volume[MAX_PATH], BOOL *all_volumes)
{
    *all_volumes = !root || !root[0];
    if (*all_volumes) { volume[0] = 0; return TRUE; }
    return recycle_volume_root(root, volume);
}

static HRESULT recycle_scan(LPCWSTR requested_root, LPSHQUERYRBINFO info, BOOL empty)
{
    WCHAR filter[MAX_PATH], root[MAX_PATH];
    BOOL all_volumes;
    if (!recycle_filter_volume(requested_root, filter, &all_volumes)) return HR_WIN32(ERROR_INVALID_NAME);
    if (!recycle_store_root(root, FALSE)) return HR_WIN32(GetLastError());
    if (!empty) { info->i64Size = 0; info->i64NumItems = 0; }
    WCHAR pattern[MAX_PATH];
    if (!lstrcpynW(pattern, root, MAX_PATH) || !recycle_append(pattern, L"R*"))
        return HR_WIN32(ERROR_FILENAME_EXCED_RANGE);
scan_again: ;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_NO_MORE_FILES)
            return S_OK_;
        return HR_WIN32(error);
    }
    HRESULT result = S_OK_;
    BOOL removed_entry = FALSE;
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || data.cFileName[0] != L'R')
            continue;
        WCHAR entry[MAX_PATH], item_volume[MAX_PATH], source[MAX_PATH], payload[MAX_PATH];
        if (!lstrcpynW(entry, root, MAX_PATH) || !recycle_append(entry, data.cFileName)) {
            result = HR_WIN32(ERROR_FILENAME_EXCED_RANGE);
            break;
        }
        RecycleRecord record;
        if (!recycle_read_entry(entry, &record, item_volume, source, payload)) continue;
        if (!all_volumes && CompareStringOrdinal(filter, -1, item_volume, -1, TRUE) != CSTR_EQUAL)
            continue;
        if (empty) {
            if (!delete_tree(entry, TRUE)) { result = HR_WIN32(GetLastError()); break; }
            removed_entry = TRUE;
            break;
        } else {
            if (info->i64NumItems == ~(ULONGLONG)0 || info->i64Size > ~(ULONGLONG)0 - record.bytes) {
                result = HR_WIN32(ERROR_INVALID_DATA);
                break;
            }
            ++info->i64NumItems;
            info->i64Size += record.bytes;
        }
    } while (FindNextFileW(find, &data));
    DWORD error = GetLastError();
    FindClose(find);
    if (SUCCEEDED(result) && error != ERROR_NO_MORE_FILES) result = HR_WIN32(error);
    if (SUCCEEDED(result) && removed_entry) goto scan_again;
    return result;
}

static BOOL recycle_root_a_to_w(LPCSTR root, WCHAR wide[MAX_PATH])
{
    if (!root || !root[0]) { wide[0] = 0; return TRUE; }
    return MultiByteToWideChar(CP_ACP, 0, root, -1, wide, MAX_PATH) != 0;
}

static BOOL recycle_entry_id_valid(LPCWSTR entry_id)
{
    if (!entry_id || wlen(entry_id) != 25 || entry_id[0] != L'R') return FALSE;
    for (unsigned i = 1; i < 25; ++i) {
        WCHAR c = entry_id[i];
        if (!((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F'))) return FALSE;
    }
    return TRUE;
}

static BOOL recycle_entry_path_from_id(LPCWSTR entry_id, WCHAR entry[MAX_PATH])
{
    if (!recycle_entry_id_valid(entry_id)) return FALSE;
    if (!recycle_store_root(entry, FALSE) || !recycle_append(entry, entry_id)) return FALSE;
    DWORD attributes = GetFileAttributesW(entry);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
           !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

SHSTDAPI_(HRESULT) Shell32RecycleQuery(LPCWSTR volume_root, BOOL all_volumes, UINT index,
                                       WCHAR entry_id[40], WCHAR display_name[MAX_PATH],
                                       WCHAR original_path[MAX_PATH], ULONGLONG *bytes,
                                       DWORD *attributes)
{
    if (!entry_id || !display_name || !original_path || !bytes || !attributes ||
        (!all_volumes && (!volume_root || !volume_root[0]))) return E_INVALIDARG_;
    entry_id[0] = display_name[0] = original_path[0] = 0;
    *bytes = 0;
    *attributes = 0;
    WCHAR filter[MAX_PATH] = {0}, root[MAX_PATH], pattern[MAX_PATH];
    BOOL all = all_volumes;
    if (all) {
        if (!recycle_filter_volume(NULL, filter, &all)) return E_INVALIDARG_;
    } else if (!recycle_filter_volume(volume_root, filter, &all)) {
        return E_INVALIDARG_;
    }
    if (!recycle_store_root(root, FALSE)) return HR_WIN32(GetLastError());
    if (!lstrcpynW(pattern, root, MAX_PATH) || !recycle_append(pattern, L"R*"))
        return HR_WIN32(ERROR_FILENAME_EXCED_RANGE);
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_NO_MORE_FILES)
            return HR_WIN32(ERROR_NO_MORE_FILES);
        return HR_WIN32(error);
    }
    UINT matched = 0;
    HRESULT result = HR_WIN32(ERROR_NO_MORE_FILES);
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || data.cFileName[0] != L'R')
            continue;
        WCHAR entry[MAX_PATH], item_volume[MAX_PATH], source[MAX_PATH], payload[MAX_PATH];
        if (!lstrcpynW(entry, root, MAX_PATH) || !recycle_append(entry, data.cFileName)) {
            result = HR_WIN32(ERROR_FILENAME_EXCED_RANGE);
            break;
        }
        RecycleRecord record;
        if (!recycle_read_entry(entry, &record, item_volume, source, payload)) continue;
        if (!all && CompareStringOrdinal(filter, -1, item_volume, -1, TRUE) != CSTR_EQUAL) continue;
        if (matched++ != index) continue;
        const WCHAR *leaf = source;
        for (const WCHAR *cursor = source; *cursor; ++cursor)
            if (*cursor == L'\\' || *cursor == L'/') leaf = cursor + 1;
        if (!*leaf || wlen(leaf) >= MAX_PATH || wlen(data.cFileName) >= 40) {
            result = HR_WIN32(ERROR_INVALID_DATA);
            break;
        }
        lstrcpynW(entry_id, data.cFileName, 40);
        lstrcpynW(display_name, leaf, MAX_PATH);
        lstrcpynW(original_path, source, MAX_PATH);
        *bytes = record.bytes;
        *attributes = record.attributes;
        result = S_OK_;
        break;
    } while (FindNextFileW(find, &data));
    DWORD error = GetLastError();
    FindClose(find);
    if (result == HR_WIN32(ERROR_NO_MORE_FILES) && error != ERROR_NO_MORE_FILES)
        result = HR_WIN32(error);
    return result;
}

SHSTDAPI_(HRESULT) Shell32RecyclePayloadPath(LPCWSTR entry_id, WCHAR path[MAX_PATH])
{
    if (!path) return E_INVALIDARG_;
    path[0] = 0;
    if (!recycle_entry_id_valid(entry_id)) return E_INVALIDARG_;
    WCHAR entry[MAX_PATH], record_path[MAX_PATH], volume[MAX_PATH], original[MAX_PATH];
    RecycleRecord record;
    if (!recycle_entry_path_from_id(entry_id, entry) ||
        !recycle_read_entry(entry, &record, volume, original, path))
        return HR_WIN32(ERROR_FILE_NOT_FOUND);
    if (!recycle_entry_paths(entry, record_path, path)) {
        path[0] = 0;
        return HR_WIN32(ERROR_FILENAME_EXCED_RANGE);
    }
    return S_OK_;
}

static BOOL recycle_split_original_path(const WCHAR *source, WCHAR parent[MAX_PATH], WCHAR leaf[MAX_PATH])
{
    SIZE_T length = wlen(source), separator = SIZE_MAX;
    if (length < 4 || length >= MAX_PATH) return FALSE;
    for (SIZE_T i = 0; i < length; ++i)
        if (source[i] == L'\\' || source[i] == L'/') separator = i;
    if (separator == SIZE_MAX || separator + 1 >= length || length - separator - 1 >= MAX_PATH)
        return FALSE;
    memcpy(parent, source, separator * sizeof(WCHAR));
    if (separator == 2) { parent[2] = L'\\'; parent[3] = 0; }
    else parent[separator] = 0;
    wcopy(leaf, source + separator + 1);
    return TRUE;
}

SHSTDAPI_(HRESULT) Shell32RecycleRestore(LPCWSTR entry_id, LPCWSTR destination_override)
{
    WCHAR entry[MAX_PATH], store_root[MAX_PATH], volume[MAX_PATH], source[MAX_PATH], payload[MAX_PATH];
    WCHAR parent[MAX_PATH], leaf[MAX_PATH], destination[MAX_PATH];
    RecycleRecord record;
    if (!recycle_entry_id_valid(entry_id)) return E_INVALIDARG_;
    if (!recycle_entry_path_from_id(entry_id, entry) ||
        !recycle_read_entry(entry, &record, volume, source, payload))
        return HR_WIN32(ERROR_FILE_NOT_FOUND);
    if (!recycle_store_root(store_root, FALSE)) return HR_WIN32(GetLastError());
    if (!recycle_volume_root(source, parent) ||
        CompareStringOrdinal(parent, -1, volume, -1, TRUE) != CSTR_EQUAL ||
        !recycle_split_original_path(source, parent, leaf))
        return HR_WIN32(ERROR_INVALID_DATA);

    if (destination_override && destination_override[0]) {
        DWORD directory_attributes = GetFileAttributesW(destination_override);
        if (directory_attributes == INVALID_FILE_ATTRIBUTES) return HR_WIN32(GetLastError());
        if (!(directory_attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (directory_attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return E_INVALIDARG_;
        lstrcpynW(parent, destination_override, MAX_PATH);
    } else {
        DWORD parent_attributes = GetFileAttributesW(parent);
        if (parent_attributes == INVALID_FILE_ATTRIBUTES && !create_dirs(parent))
            return HR_WIN32(GetLastError());
    }
    if (!lstrcpynW(destination, parent, MAX_PATH) || !recycle_append(destination, leaf))
        return HR_WIN32(ERROR_FILENAME_EXCED_RANGE);
    BOOL destination_inside_store = path_is_same_or_child(store_root, destination);
    BOOL store_inside_destination = path_is_same_or_child(destination, store_root);
    if (destination_inside_store || store_inside_destination) {
        char store_text[MAX_PATH * 3], destination_text[MAX_PATH * 3], message[MAX_PATH * 6 + 96];
        w2a(store_root, store_text, sizeof(store_text));
        w2a(destination, destination_text, sizeof(destination_text));
        wsprintfA(message, "[shell32] recycle restore overlap %u/%u store=%s destination=%s\n",
                  destination_inside_store, store_inside_destination, store_text, destination_text);
        OutputDebugStringA(message);
        return HR_WIN32(ERROR_INVALID_PARAMETER);
    }

    WCHAR payload_volume[MAX_PATH], destination_volume[MAX_PATH];
    if (!recycle_volume_root(payload, payload_volume) ||
        !recycle_volume_root(destination, destination_volume)) return HR_WIN32(GetLastError());
    for (unsigned attempt = 0; attempt < 64; ++attempt) {
        if (GetFileAttributesW(destination) != INVALID_FILE_ATTRIBUTES) {
            WCHAR unique[MAX_PATH];
            if (!rename_on_collision(destination, unique)) return HR_WIN32(GetLastError());
            lstrcpynW(destination, unique, MAX_PATH);
        }
        BOOL restored;
        if (CompareStringOrdinal(payload_volume, -1, destination_volume, -1, TRUE) == CSTR_EQUAL) {
            restored = MoveFileExW(payload, destination, 0);
        } else if (record.attributes & FILE_ATTRIBUTE_DIRECTORY) {
            restored = copy_tree(payload, destination, FALSE, FALSE, TRUE);
            if (restored && !delete_tree(payload, TRUE)) return HR_WIN32(GetLastError());
        } else {
            restored = CopyFileW(payload, destination, TRUE);
            if (restored && !DeleteFileW(payload)) return HR_WIN32(GetLastError());
        }
        if (restored) {
            delete_tree(entry, TRUE); /* Stale metadata is ignored if cleanup is interrupted. */
            return S_OK_;
        }
        DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) return HR_WIN32(error);
        WCHAR unique[MAX_PATH];
        if (!rename_on_collision(destination, unique)) return HR_WIN32(GetLastError());
        lstrcpynW(destination, unique, MAX_PATH);
    }
    return HR_WIN32(ERROR_FILE_EXISTS);
}

static int file_operation_error(SHFILEOPSTRUCTW *op, DWORD error)
{
    if (op->fFlags & (FOF_NOERRORUI | FOF_NOCONFIRMATION))
        op->fAnyOperationsAborted = TRUE;
    return error ? (int)error : 0x7C; /* DE_INVALIDFILES */
}

/* FO_MOVE 1, FO_COPY 2, FO_DELETE 3, FO_RENAME 4; the lists are double-NUL-terminated */
SHSTDAPI_(int) SHFileOperationW(SHFILEOPSTRUCTW *op)
{
    if (!op) return ERROR_INVALID_PARAMETER;
    op->fAnyOperationsAborted = FALSE;
    if (!op->pFrom || !*op->pFrom) return 0x7C;             /* DE_INVALIDFILES */
    const WCHAR *to = op->pTo;
    const BOOL multi_dest = (op->fFlags & 0x0001 /* FOF_MULTIDESTFILES */) != 0;
    if (multi_dest && op->wFunc != 3 /* FO_DELETE */) {
        SIZE_T source_count = 0, dest_count = 0;
        const WCHAR *source = op->pFrom, *destination = op->pTo;
        while (*source) { ++source_count; source += wlen(source) + 1; }
        while (destination && *destination) {
            ++dest_count;
            destination += wlen(destination) + 1;
        }
        /* Preflight cardinality so a short/long destination list cannot
           silently remap later items or leave a partial operation. */
        if (source_count != dest_count) return 0x7C;
    }
    for (const WCHAR *from = op->pFrom; from && *from; from += wlen(from) + 1) {
        WCHAR dest[MAX_PATH];
        if (op->wFunc != 3) {
            if (!to || !*to) return 0x7C;                   /* DE_INVALIDFILES */
            if (wlen(to) >= MAX_PATH) return 0x7C;
            wcopy(dest, to);
            /* A multi-destination list maps each source to a complete path.
               The single-destination form may instead name a directory. */
            DWORD da = GetFileAttributesW(dest);
            if (!multi_dest && op->wFunc != 4 && da != INVALID_FILE_ATTRIBUTES &&
                (da & FILE_ATTRIBUTE_DIRECTORY)) {
                const WCHAR *name = from;
                for (const WCHAR *c = from; *c; c++) if (*c == '\\' || *c == '/') name = c + 1;
                int dl = wlen(dest);
                if (dl + wlen(name) + 2 >= MAX_PATH) return 0x7C;
                if (dl && dest[dl - 1] != '\\') dest[dl++] = '\\';
                wcopy(dest + dl, name);
            }
            if ((op->fFlags & FOF_RENAMEONCOLLISION) &&
                GetFileAttributesW(dest) != INVALID_FILE_ATTRIBUTES) {
                WCHAR renamed[MAX_PATH];
                if (!rename_on_collision(dest, renamed))
                    return file_operation_error(op, GetLastError());
                wcopy(dest, renamed);
            }
            if (multi_dest) to += wlen(to) + 1;
        }
        BOOL ok;
        switch (op->wFunc) {
        case 1: case 4:
            ok = MoveFileExW(from, dest,
                             ((op->fFlags & FOF_NORECURSION) ? 0 : MOVEFILE_COPY_ALLOWED) |
                             ((op->fFlags & FOF_NOCONFIRMATION) ? MOVEFILE_REPLACE_EXISTING : 0));
            break;
        case 2:
            ok = copy_tree(from, dest, (op->fFlags & FOF_NOCONFIRMATION) != 0,
                           (op->fFlags & FOF_RENAMEONCOLLISION) != 0,
                           (op->fFlags & FOF_NORECURSION) == 0);
            break;
        case 3:
            ok = (op->fFlags & FOF_ALLOWUNDO)
                     ? recycle_item(from)
                     : delete_tree(from, (op->fFlags & FOF_NORECURSION) == 0);
            break;
        default: return ERROR_INVALID_PARAMETER;
        }
        if (!ok) return file_operation_error(op, GetLastError());
    }
    return 0;
}

static WCHAR *string_a2w(LPCSTR s, BOOL multi)
{
    if (!s) return 0;
    int n = 0;
    if (multi) {
        while (s[n] || s[n + 1]) n++;
        n += 2;
    } else {
        while (s[n]) n++;
        n++;
    }
    WCHAR *w = LocalAlloc(LMEM_ZEROINIT, 2 * (SIZE_T)n);
    if (w) MultiByteToWideChar(CP_UTF8, 0, s, n, w, n);
    return w;
}

SHSTDAPI_(int) SHFileOperationA(SHFILEOPSTRUCTA *op)
{
    if (!op) return ERROR_INVALID_PARAMETER;
    SHFILEOPSTRUCTW w;
    w.hwnd = op->hwnd; w.wFunc = op->wFunc; w.fFlags = op->fFlags;
    w.pFrom = string_a2w(op->pFrom, TRUE);
    w.pTo = string_a2w(op->pTo, (op->fFlags & FOF_MULTIDESTFILES) != 0);
    w.hNameMappings = 0; w.lpszProgressTitle = 0;
    int r = SHFileOperationW(&w);
    op->fAnyOperationsAborted = w.fAnyOperationsAborted;
    LocalFree((void *)w.pFrom);
    LocalFree((void *)w.pTo);
    return r;
}

/* -----------------------------------------------------------------------
 * File information (no icons: programs draw their own)
 * ----------------------------------------------------------------------- */

HIMAGELIST sys_image_list(int small);
int sys_icon_index(const WCHAR *path, DWORD attrs);
int sys_stock_icon_index(SHSTOCKICONID id);
int sys_virtual_icon_index(const WCHAR *path);
LPCWSTR sys_virtual_namespace_name(const WCHAR *path);

static DWORD_PTR file_info(LPCWSTR path, DWORD attrs, SHFILEINFOW *info, UINT flags)
{
    WCHAR pbuf[MAX_PATH];
    if ((flags & 0x8 /* SHGFI_PIDL */) && path) {
        if (!SHGetPathFromIDListW((LPCITEMIDLIST)path, pbuf)) return 0;
        path = pbuf;
    }
    if (!path) return 0;
    int virtual_index = sys_virtual_icon_index(path);
    BOOL virtual_namespace = virtual_index >= 0;
    DWORD a = attrs;
    if (virtual_namespace) {
        a = FILE_ATTRIBUTE_DIRECTORY;
    } else if (!(flags & 0x10 /* SHGFI_USEFILEATTRIBUTES */)) {
        a = GetFileAttributesW(path);
        if (a == INVALID_FILE_ATTRIBUTES) return 0;
    }
    int small = (flags & 0x1 /* SHGFI_SMALLICON */) != 0;
    if (info) for (unsigned i = 0; i < sizeof(*info); i++) ((BYTE *)info)[i] = 0;
    if (info && (flags & (0x4000 /* SHGFI_SYSICONINDEX */ | 0x100 /* SHGFI_ICON */))) {
        info->iIcon = virtual_namespace ? virtual_index : sys_icon_index(path, a);
        if (flags & 0x100) info->hIcon = ImageList_GetIcon(sys_image_list(small), info->iIcon, ILD_TRANSPARENT);
    }
    if (info && (flags & 0x200 /* SHGFI_DISPLAYNAME */)) {
        const WCHAR *name = sys_virtual_namespace_name(path);
        if (!name) {
            name = path;
            for (const WCHAR *c = path; *c; c++) if ((*c == '\\' || *c == '/') && c[1]) name = c + 1;
        }
        int k = 0;
        for (; name[k] && k < MAX_PATH - 1; k++) info->szDisplayName[k] = name[k];
        if (k && info->szDisplayName[k - 1] == '\\' && k > 3) k--;
        info->szDisplayName[k] = 0;
    }
    if (info && (flags & 0x400 /* SHGFI_TYPENAME */)) {
        const char *t = (a & FILE_ATTRIBUTE_DIRECTORY) ? "File folder" : ends_with(path, ".exe") ? "Application" :
                        ends_with(path, ".txt") ? "Text Document" : ends_with(path, ".dll") ? "Application extension" :
                        ends_with(path, ".7z") ? "7Z Archive" : ends_with(path, ".zip") ? "Compressed (zipped) Folder" : "File";
        u2w(t, info->szTypeName, 80);
    }
    if (info && (flags & 0x800 /* SHGFI_ATTRIBUTES */))
        info->dwAttributes = (a & FILE_ATTRIBUTE_DIRECTORY) ? 0x20000000 | 0x80000000 : 0x40000000;   /* FOLDER|HASSUBFOLDER : FILESYSTEM */
    if (flags & 0x4000) return (DWORD_PTR)sys_image_list(small);
    return 1;
}

/* Filled in a copy, and only @n bytes of it given back: a caller may pass
 * a smaller structure (ShareX's, through .NET, is the ANSI one's size),
 * and the bytes past it are its stack */
SHSTDAPI_(DWORD_PTR) SHGetFileInfoW(LPCWSTR path, DWORD attrs, SHFILEINFOW *info, UINT n, UINT flags)
{
    SHFILEINFOW copy;
    DWORD_PTR r = file_info(path, attrs, info ? &copy : NULL, flags);
    if (info && r) for (UINT i = 0; i < n && i < sizeof(copy); i++) ((BYTE *)info)[i] = ((BYTE *)&copy)[i];
    return r;
}

static BOOL file_info_field_fits(UINT bytes, SIZE_T offset, SIZE_T field_size)
{
    return offset <= bytes && field_size <= (SIZE_T)bytes - offset;
}

SHSTDAPI_(DWORD_PTR) SHGetFileInfoA(LPCSTR path, DWORD attrs, SHFILEINFOA *info, UINT n, UINT flags)
{
    WCHAR w[MAX_PATH];
    LPCWSTR p = (LPCWSTR)path;
    if (!(flags & 0x8) && path) { MultiByteToWideChar(CP_ACP, 0, path, -1, w, MAX_PATH); p = w; }
    SHFILEINFOW wi = {0};
    DWORD_PTR r = SHGetFileInfoW(p, attrs, info ? &wi : NULL, sizeof(wi), flags);
    if (r && info) {
        if (file_info_field_fits(n, offsetof(SHFILEINFOA, hIcon), sizeof(info->hIcon)))
            info->hIcon = wi.hIcon;
        if (file_info_field_fits(n, offsetof(SHFILEINFOA, iIcon), sizeof(info->iIcon)))
            info->iIcon = wi.iIcon;
        if (file_info_field_fits(n, offsetof(SHFILEINFOA, dwAttributes), sizeof(info->dwAttributes)))
            info->dwAttributes = wi.dwAttributes;
        if (file_info_field_fits(n, offsetof(SHFILEINFOA, szDisplayName), sizeof(info->szDisplayName)))
            WideCharToMultiByte(CP_ACP, 0, wi.szDisplayName, -1, info->szDisplayName,
                                sizeof(info->szDisplayName), NULL, NULL);
        if (file_info_field_fits(n, offsetof(SHFILEINFOA, szTypeName), sizeof(info->szTypeName)))
            WideCharToMultiByte(CP_ACP, 0, wi.szTypeName, -1, info->szTypeName,
                                sizeof(info->szTypeName), NULL, NULL);
    }
    return r;
}

SHSTDAPI_(HICON) ExtractIconW(HINSTANCE h, LPCWSTR file, UINT i)
{
    (void)h;
    if (!file) return NULL;
    WCHAR system_path[MAX_PATH];
    UINT length = GetSystemDirectoryW(system_path, ARRAYSIZE(system_path));
    static const WCHAR library[] = L"\\shell32.dll";
    if (!length || length + ARRAYSIZE(library) > ARRAYSIZE(system_path)) return NULL;
    system_path[length] = L'\\';
    memcpy(system_path + length + 1, library + 1, sizeof(library) - sizeof(WCHAR));
    if (CompareStringOrdinal(file, -1, system_path, -1, TRUE) != CSTR_EQUAL) return NULL;
    HIMAGELIST list = sys_image_list(0);
    return list ? ImageList_GetIcon(list, (int)i, ILD_TRANSPARENT) : NULL;
}
static BOOL extract_icon_library_path(WCHAR path[MAX_PATH])
{
    UINT length = GetSystemDirectoryW(path, MAX_PATH);
    static const WCHAR library[] = L"\\shell32.dll";
    if (!length || length + ARRAYSIZE(library) > MAX_PATH) return FALSE;
    path[length] = L'\\';
    memcpy(path + length + 1, library + 1, sizeof(library) - sizeof(WCHAR));
    return TRUE;
}

SHSTDAPI_(UINT) ExtractIconExW(LPCWSTR file, int i, HICON *large, HICON *small, UINT n)
{
    HIMAGELIST large_list = sys_image_list(0);
    HIMAGELIST small_list = sys_image_list(1);
    int large_count = large_list ? ImageList_GetImageCount(large_list) : 0;
    int small_count = small_list ? ImageList_GetImageCount(small_list) : 0;
    int icon_count = large_count < small_count ? large_count : small_count;
    UINT clear_count = n < (UINT)icon_count ? n : (UINT)icon_count;
    for (UINT k = 0; k < clear_count; ++k) {
        if (large) large[k] = NULL;
        if (small) small[k] = NULL;
    }

    WCHAR expected[MAX_PATH];
    if (!file || !extract_icon_library_path(expected) ||
        CompareStringOrdinal(file, -1, expected, -1, TRUE) != CSTR_EQUAL)
        return 0;
    if (i == -1) return (UINT)icon_count;
    if (i < 0 || i >= icon_count || !icon_count) return 0;

    UINT available = n;
    if (available > (UINT)(icon_count - i)) available = (UINT)(icon_count - i);
    UINT extracted = 0;
    for (UINT k = 0; k < available; ++k) {
        HICON large_icon = large ? ImageList_GetIcon(large_list, i + (int)k,
                                                      ILD_TRANSPARENT) : NULL;
        HICON small_icon = small ? ImageList_GetIcon(small_list, i + (int)k,
                                                      ILD_TRANSPARENT) : NULL;
        if (large) large[k] = large_icon;
        if (small) small[k] = small_icon;
        if (large_icon || small_icon) ++extracted;
    }
    return extracted;
}
SHSTDAPI_(UINT) ExtractIconExA(LPCSTR file, int i, HICON *large, HICON *small, UINT n)
{
    WCHAR wide[MAX_PATH];
    if (!file || !MultiByteToWideChar(CP_ACP, 0, file, -1, wide, ARRAYSIZE(wide)))
        return ExtractIconExW(NULL, i, large, small, n);
    return ExtractIconExW(wide, i, large, small, n);
}
__declspec(dllimport) BOOL WINAPI NovaAppBarCall(HWND h, DWORD op, UINT edge, UINT callback, RECT *rect);

SHSTDAPI_(UINT_PTR) SHAppBarMessage(DWORD msg, PAPPBARDATA data)
{
    if (!data || data->cbSize < sizeof(*data)) return 0;
    DWORD op;
    switch (msg) {
    case ABM_NEW:      op = NOVA_APPBAR_NEW; break;
    case ABM_REMOVE:   op = NOVA_APPBAR_REMOVE; break;
    case ABM_QUERYPOS: op = NOVA_APPBAR_QUERYPOS; break;
    case ABM_SETPOS:   op = NOVA_APPBAR_SETPOS; break;
    default: return 0;
    }
    return NovaAppBarCall(data->hWnd, op, data->uEdge, data->uCallbackMessage, &data->rc);
}
SHSTDAPI_(HICON) ExtractAssociatedIconW(HINSTANCE h, LPWSTR path, WORD *i) { (void)h; (void)path; (void)i; return 0; }

/* -----------------------------------------------------------------------
 * Desktop integration that NovaOS programs don't get
 * ----------------------------------------------------------------------- */
/* Files dropped on a window (WM_DROPFILES): the handle holds a DROPFILES
 * block with the list; user32 makes it from drops other programs send */
__declspec(dllimport) BOOL WINAPI NovaAcceptDrops(HWND h, DWORD mask, BOOL on);

SHSTDAPI_(void) DragAcceptFiles(HWND h, BOOL accept)
{
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    SetWindowLongW(h, GWL_EXSTYLE, accept ? ex | WS_EX_ACCEPTFILES : ex & ~WS_EX_ACCEPTFILES);
    NovaAcceptDrops(h, 1, accept);
}

/* the i-th file (or the count for i = -1): UTF-16 in the block, or ANSI */
static const void *drop_file(HANDLE drop, UINT i, int *wide, UINT *count)
{
    if (wide) *wide = 0;
    if (count) *count = 0;
    if (!drop || !wide || !count) return NULL;
    SIZE_T size = GlobalSize(drop);
    if (size < sizeof(DROPFILES)) return NULL;
    const DROPFILES *d = GlobalLock(drop);
    if (!d) return NULL;

    const void *found = NULL;
    UINT n = 0;
    BOOL valid = d->pFiles >= sizeof(*d) && d->pFiles <= size;
    SIZE_T offset = d->pFiles;
    *wide = d->fWide != FALSE;
    if (valid && d->fWide) {
        valid = !(offset & (sizeof(WCHAR) - 1)) && size - offset >= 2 * sizeof(WCHAR);
        SIZE_T units = valid ? (size - offset) / sizeof(WCHAR) : 0;
        const WCHAR *list = (const WCHAR *)((const BYTE *)d + offset);
        SIZE_T pos = 0;
        while (valid && pos < units) {
            if (!list[pos]) {
                valid = pos + 1 < units && list[pos + 1] == 0;
                break;
            }
            SIZE_T start = pos;
            while (pos < units && list[pos]) ++pos;
            if (pos == units || n == (UINT)-1) { valid = FALSE; break; }
            if (n == i) found = list + start;
            ++n;
            ++pos;
            if (pos < units && !list[pos]) {
                valid = TRUE;
                break;
            }
        }
        if (pos >= units) valid = FALSE;
    } else if (valid) {
        SIZE_T bytes = size - offset;
        valid = bytes >= 2;
        const char *list = (const char *)d + offset;
        SIZE_T pos = 0;
        while (valid && pos < bytes) {
            if (!list[pos]) {
                valid = pos + 1 < bytes && list[pos + 1] == 0;
                break;
            }
            SIZE_T start = pos;
            while (pos < bytes && list[pos]) ++pos;
            if (pos == bytes || n == (UINT)-1) { valid = FALSE; break; }
            if (n == i) found = list + start;
            ++n;
            ++pos;
            if (pos < bytes && !list[pos]) {
                valid = TRUE;
                break;
            }
        }
        if (pos >= bytes) valid = FALSE;
    }
    if (valid) *count = n;
    else found = NULL;
    GlobalUnlock(drop);
    return found;
}

SHSTDAPI_(UINT) DragQueryFileW(HANDLE drop, UINT i, LPWSTR buf, UINT n)
{
    int wide = 1;
    UINT count;
    const void *f = drop_file(drop, i, &wide, &count);
    UINT r;
    if (i == 0xFFFFFFFF) r = count;
    else if (!f) r = 0;
    else if (wide) {
        UINT len = wlen(f);
        if (!buf || !n) r = len;
        else { UINT k = len < n - 1 ? len : n - 1; for (UINT j = 0; j < k; j++) buf[j] = ((const WCHAR *)f)[j]; buf[k] = 0; r = k; }
    } else {
        int len = MultiByteToWideChar(CP_ACP, 0, f, -1, NULL, 0) - 1;
        if (!buf || !n) r = (UINT)len;
        else { WCHAR t[MAX_PATH]; MultiByteToWideChar(CP_ACP, 0, f, -1, t, MAX_PATH); UINT k = (UINT)len < n - 1 ? (UINT)len : n - 1; for (UINT j = 0; j < k; j++) buf[j] = t[j]; buf[k] = 0; r = k; }
    }
    if (drop) GlobalUnlock(drop);
    return r;
}

SHSTDAPI_(UINT) DragQueryFileA(HANDLE drop, UINT i, LPSTR buf, UINT n)
{
    int wide = 0;
    UINT count = 0;
    const void *file = drop_file(drop, i, &wide, &count);
    if (i == 0xFFFFFFFF) return count;
    if (!file) return 0;
    if (!wide) {
        UINT len = (UINT)strlen((const char *)file);
        if (!buf || !n) return len;
        UINT copy = len < n - 1 ? len : n - 1;
        CopyMemory(buf, file, copy);
        buf[copy] = 0;
        return copy;
    }
    int bytes = WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)file, -1, NULL, 0, NULL, NULL);
    if (bytes <= 0) return 0;
    UINT len = (UINT)bytes - 1;
    if (!buf || !n) return len;
    char *converted = LocalAlloc(LMEM_FIXED, (SIZE_T)bytes);
    if (!converted) { buf[0] = 0; return 0; }
    if (!WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)file, -1, converted, bytes, NULL, NULL)) {
        LocalFree(converted);
        buf[0] = 0;
        return 0;
    }
    UINT copy = len < n - 1 ? len : n - 1;
    CopyMemory(buf, converted, copy);
    buf[copy] = 0;
    LocalFree(converted);
    return copy;
}

SHSTDAPI_(BOOL) DragQueryPoint(HANDLE drop, POINT *pt)
{
    const DROPFILES *d = drop ? GlobalLock(drop) : NULL;
    if (!d) { if (pt) pt->x = pt->y = 0; return FALSE; }
    if (pt) *pt = d->pt;
    BOOL nc = d->fNC;
    GlobalUnlock(drop);
    return !nc;
}

SHSTDAPI_(void) DragFinish(HANDLE drop) { if (drop) GlobalFree(drop); }
SHSTDAPI_(BOOL) Shell_NotifyIconW(DWORD msg, void *data) { (void)msg; (void)data; return FALSE; }   /* no tray icons */
SHSTDAPI_(BOOL) Shell_NotifyIconA(DWORD msg, void *data) { (void)msg; (void)data; return FALSE; }
SHSTDAPI_(HRESULT) Shell_NotifyIconGetRect(const void *id, RECT *r) { (void)id; if (r) SetRectEmpty(r); return E_FAIL; }
SHSTDAPI_(void) SHChangeNotify(LONG ev, UINT flags, LPCVOID a, LPCVOID b) { (void)ev; (void)flags; (void)a; (void)b; }

/* Change-notification registrations (ordinals 2 and 4): each gets an ID
 * that SHChangeNotifyDeregister ends.  Nothing reports shell changes to
 * them yet (SHChangeNotify above delivers nothing), so a window that
 * registers simply hears no news, as on a system where nothing changes. */
static volatile LONG g_notify_next, g_notify_live[64];
SHSTDAPI_(ULONG) SHChangeNotifyRegister(HWND w, int sources, LONG events, UINT msg, int n, const void *entries)
{
    (void)sources; (void)events; (void)msg; (void)entries;
    if (!w || n < 1) return 0;
    for (int i = 0; i < 64; i++)
        if (!g_notify_live[i]) {
            LONG id = InterlockedIncrement(&g_notify_next);
            if (!InterlockedCompareExchange(&g_notify_live[i], id, 0)) return (ULONG)id;
        }
    return 0;
}
SHSTDAPI_(BOOL) SHChangeNotifyDeregister(ULONG id)
{
    for (int i = 0; id && i < 64; i++)
        if (InterlockedCompareExchange(&g_notify_live[i], 0, (LONG)id) == (LONG)id) return TRUE;
    return FALSE;
}
SHSTDAPI_(BOOL) IsUserAnAdmin(void) { return token_dword(20 /* TokenElevation */, 0) != 0; }   /* elevated? */
static BOOL recycle_root_a_valid(LPCSTR root)
{
    if (!root) return TRUE;
    SIZE_T length = 0;
    while (length <= MAX_PATH && root[length]) ++length;
    return length <= MAX_PATH;
}

static BOOL recycle_root_w_valid(LPCWSTR root)
{
    if (!root) return TRUE;
    SIZE_T length = 0;
    while (length <= MAX_PATH && root[length]) ++length;
    return length <= MAX_PATH;
}

SHSTDAPI_(HRESULT) SHQueryRecycleBinA(LPCSTR root, LPSHQUERYRBINFO info)
{
    if (!info || info->cbSize != sizeof(*info) || !recycle_root_a_valid(root))
        return E_INVALIDARG_;
    WCHAR wide[MAX_PATH];
    if (!recycle_root_a_to_w(root, wide)) return E_INVALIDARG_;
    return recycle_scan(wide, info, FALSE);
}

SHSTDAPI_(HRESULT) SHQueryRecycleBinW(LPCWSTR root, LPSHQUERYRBINFO info)
{
    if (!info || info->cbSize != sizeof(*info) || !recycle_root_w_valid(root))
        return E_INVALIDARG_;
    return recycle_scan(root, info, FALSE);
}

static BOOL recycle_empty_flags_valid(DWORD flags)
{
    return !(flags & ~(SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND));
}

SHSTDAPI_(HRESULT) SHEmptyRecycleBinA(HWND owner, LPCSTR root, DWORD flags)
{
    (void)owner;
    if (!recycle_root_a_valid(root) || !recycle_empty_flags_valid(flags))
        return E_INVALIDARG_;
    WCHAR wide[MAX_PATH];
    if (!recycle_root_a_to_w(root, wide)) return E_INVALIDARG_;
    return recycle_scan(wide, NULL, TRUE);
}

SHSTDAPI_(HRESULT) SHEmptyRecycleBinW(HWND owner, LPCWSTR root, DWORD flags)
{
    (void)owner;
    if (!recycle_root_w_valid(root) || !recycle_empty_flags_valid(flags))
        return E_INVALIDARG_;
    return recycle_scan(root, NULL, TRUE);
}
SHSTDAPI_(int) ShellAboutW(HWND h, LPCWSTR app, LPCWSTR other, HICON icon)
{
    (void)icon;
    WCHAR text[512];
    int o = 0;
    const char *head = "NovaOS\n";
    while (*head) text[o++] = (WCHAR)*head++;
    for (const WCHAR *c = other; c && *c && o < 500; c++) text[o++] = *c;
    text[o] = 0;
    char a[1024], t[256];
    w2a(text, a, sizeof(a));
    if (app) w2a(app, t, sizeof(t)); else t[0] = 0;
    MessageBoxA(h, a, t, 0);
    return 1;
}

/* SHGetMalloc: the IMalloc every shell caller frees PIDLs with (the process heap) */
typedef struct Malloc { const struct MallocVtbl *v; } Malloc;
struct MallocVtbl {
    HRESULT (WINAPI *QueryInterface)(Malloc *, REFIID, void **);
    ULONG (WINAPI *AddRef)(Malloc *);
    ULONG (WINAPI *Release)(Malloc *);
    void *(WINAPI *Alloc)(Malloc *, SIZE_T);
    void *(WINAPI *Realloc)(Malloc *, void *, SIZE_T);
    void (WINAPI *Free)(Malloc *, void *);
    SIZE_T (WINAPI *GetSize)(Malloc *, void *);
    int (WINAPI *DidAlloc)(Malloc *, void *);
    void (WINAPI *HeapMinimize)(Malloc *);
};
static HRESULT WINAPI m_qi(Malloc *m, REFIID r, void **o) { (void)r; *o = m; return S_OK_; }
static ULONG WINAPI m_ref(Malloc *m) { (void)m; return 1; }
static void *WINAPI m_alloc(Malloc *m, SIZE_T n) { (void)m; return HeapAlloc(GetProcessHeap(), 0, n); }
static void *WINAPI m_realloc(Malloc *m, void *p, SIZE_T n)
{
    (void)m;
    if (!p) return HeapAlloc(GetProcessHeap(), 0, n);
    if (!n) { HeapFree(GetProcessHeap(), 0, p); return 0; }
    return HeapReAlloc(GetProcessHeap(), 0, p, n);
}
static void WINAPI m_free(Malloc *m, void *p) { (void)m; if (p) HeapFree(GetProcessHeap(), 0, p); }
static SIZE_T WINAPI m_size(Malloc *m, void *p) { (void)m; return p ? HeapSize(GetProcessHeap(), 0, p) : (SIZE_T)-1; }
static int WINAPI m_did(Malloc *m, void *p) { (void)m; (void)p; return -1; }
static void WINAPI m_min(Malloc *m) { (void)m; }
static const struct MallocVtbl g_malloc_vtbl = { m_qi, m_ref, m_ref, m_alloc, m_realloc, m_free, m_size, m_did, m_min };
static Malloc g_malloc = { &g_malloc_vtbl };

SHSTDAPI_(HRESULT) SHGetMalloc(void **out) { *out = &g_malloc; return S_OK_; }
/* SHGetDesktopFolder: folder.c */
SHSTDAPI_(HRESULT) SHGetStockIconInfo(SHSTOCKICONID id, UINT flags, SHSTOCKICONINFO *info)
{
    if (!info) return E_POINTER;
    if (info->cbSize != sizeof(*info)) return E_INVALIDARG_;
    const UINT supported_flags = SHGSI_ICON | SHGSI_SYSICONINDEX | SHGSI_LINKOVERLAY |
                                 SHGSI_SELECTED | SHGSI_SMALLICON | SHGSI_SHELLICONSIZE;
    if ((flags & ~supported_flags) || id < 0 || id >= SIID_MAX_ICONS) return E_INVALIDARG_;
    /* No stock-icon overlay slot is available in this image list yet. */
    if (flags & SHGSI_LINKOVERLAY) return E_NOTIMPL_;
    int index = sys_stock_icon_index(id);
    if (index < 0) return E_NOTIMPL_;
    HIMAGELIST list = sys_image_list((flags & SHGSI_SMALLICON) != 0);
    if (!list) return E_FAIL_;

    SHSTOCKICONINFO result;
    ZeroMemory(&result, sizeof(result));
    result.cbSize = sizeof(result);
    result.iSysImageIndex = index;
    result.iIcon = index;
    UINT system_path_length = GetSystemDirectoryW(result.szPath, ARRAYSIZE(result.szPath));
    static const WCHAR library[] = L"\\shell32.dll";
    if (!system_path_length || system_path_length + ARRAYSIZE(library) > ARRAYSIZE(result.szPath))
        return E_FAIL_;
    result.szPath[system_path_length] = L'\\';
    memcpy(result.szPath + system_path_length + 1, library + 1, sizeof(library) - sizeof(WCHAR));

    if (flags & SHGSI_ICON) {
        UINT icon_flags = ILD_TRANSPARENT;
        if (flags & SHGSI_SELECTED) icon_flags |= ILD_SELECTED;
        result.hIcon = ImageList_GetIcon(list, index, icon_flags);
        if (!result.hIcon) return E_FAIL_;
    }
    memcpy(info, &result, sizeof(result));
    return S_OK_;
}
SHSTDAPI_(HRESULT) SetCurrentProcessExplicitAppUserModelID(LPCWSTR id) { (void)id; return S_OK_; }
SHSTDAPI_(HRESULT) GetCurrentProcessExplicitAppUserModelID(LPWSTR *id) { *id = 0; return E_FAIL_; }
/* Shell items: shellitem.c */

/* A window's property store (its AppUserModelID, relaunch command...):
 * kept in memory by propsys; the taskbar does not read it */
typedef HRESULT (WINAPI *PSCreateMemoryPropertyStore_t)(REFIID, void **);
SHSTDAPI_(HRESULT) SHGetPropertyStoreForWindow(HWND h, REFIID iid, void **out)
{
    (void)h;
    if (!out) return E_POINTER;
    *out = 0;
    HMODULE ps = LoadLibraryA("propsys.dll");
    PSCreateMemoryPropertyStore_t create = ps ? (PSCreateMemoryPropertyStore_t)GetProcAddress(ps, "PSCreateMemoryPropertyStore") : 0;
    return create ? create(iid, out) : E_NOTIMPL;
}

/* Notifications are always welcome (QUNS_ACCEPTS_NOTIFICATIONS) */
SHSTDAPI_(HRESULT) SHQueryUserNotificationState(int *state)
{
    if (!state) return E_POINTER;
    *state = 5;
    return S_OK;
}

/* Explorer selecting files in a folder window: no Explorer to ask */
SHSTDAPI_(HRESULT) SHOpenFolderAndSelectItems(const void *folder, UINT n, const void **items, DWORD flags)
{
    (void)folder; (void)n; (void)items; (void)flags;
    return E_NOTIMPL;
}

/* The default-programs registration object (IApplicationAssociationRegistration):
 * Windows makes CLSID_ApplicationAssociationRegistration, which NovaOS has no
 * server for, so the class is not registered, as on a Windows without it */
SHSTDAPI_(HRESULT) SHCreateAssociationRegistration(REFIID iid, void **out)
{
    (void)iid;
    if (!out) return E_POINTER;
    *out = 0;
    return (HRESULT)0x80040154L;                        /* REGDB_E_CLASSNOTREG */
}

/* The last case-insensitive match of @find in @s that starts before @last
 * (the end of @s when NULL); shell32 exports it as shlwapi does (Godot
 * finds its own path's extension with it) */
static WCHAR fold_ch(WCHAR c) { return (WCHAR)(ULONG_PTR)CharLowerW((LPWSTR)(ULONG_PTR)c); }

SHSTDAPI_(LPWSTR) StrRStrIW(LPCWSTR s, LPCWSTR last, LPCWSTR find)
{
    if (!s || !find || !*find) return 0;
    int n = lstrlenW(find);
    if (!last) last = s + lstrlenW(s);
    for (LPCWSTR p = last - 1; p >= s; p--) {
        int i = 0;
        while (i < n && p[i] && fold_ch(p[i]) == fold_ch(find[i])) i++;
        if (i == n) return (LPWSTR)p;
    }
    return 0;
}
