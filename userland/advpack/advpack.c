/*
 * advpack.dll — the Advanced INF installer's helpers that installers built
 * with IExpress call on their own: whether the user is an administrator,
 * deleting a folder tree (also as a rundll32 entry point, which an
 * installer leaves in RunOnce to remove its temporary folder at the next
 * sign-in), and a file's version from its version resource.  The DirectX
 * End-User Runtimes' DXSETUP needs these before it installs anything.
 * Written for NovaOS from the documented interface.
 */
#include <windows.h>
#include <winsec.h>
#include <string.h>

#define ADVPACK __declspec(dllexport)

#define ADN_DEL_IF_EMPTY       0x00000001
#define ADN_DONT_DEL_SUBDIRS   0x00000002
#define ADN_DONT_DEL_DIR       0x00000004
#define ADN_DEL_UNC_PATHS      0x00000008

#define S_OK_    ((HRESULT)0)
#define E_FAIL_  ((HRESULT)0x80004005L)
#define E_INVALIDARG_ ((HRESULT)0x80070057L)

/* -----------------------------------------------------------------------
 * IsNTAdmin: whether this process runs with the Administrators group
 * ----------------------------------------------------------------------- */
ADVPACK BOOL WINAPI IsNTAdmin(DWORD reserved, LPDWORD reserved2)
{
    (void)reserved; (void)reserved2;
    SID_IDENTIFIER_AUTHORITY nt = { SECURITY_NT_AUTHORITY };
    PSID admins = NULL;
    BOOL member = FALSE;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &admins)) {
        if (!CheckTokenMembership(NULL, admins, &member)) member = FALSE;
        FreeSid(admins);
    }
    return member;
}

/* -----------------------------------------------------------------------
 * DelNode: a file, or a folder with what is in it
 * ----------------------------------------------------------------------- */
static BOOL dots(const WCHAR *n) { return n[0] == '.' && (!n[1] || (n[1] == '.' && !n[2])); }

static BOOL remove_tree(WCHAR *path, DWORD flags, BOOL top)
{
    DWORD attrs = GetFileAttributesW(path);
    if (attrs == INVALID_FILE_ATTRIBUTES) return FALSE;
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL);
        return DeleteFileW(path);
    }
    BOOL ok = TRUE;
    if (!(flags & ADN_DEL_IF_EMPTY)) {
        int n = lstrlenW(path);
        if (n + 3 >= MAX_PATH) return FALSE;
        lstrcatW(path, L"\\*");
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(path, &fd);
        path[n] = 0;
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (dots(fd.cFileName)) continue;
                if (n + 2 + lstrlenW(fd.cFileName) >= MAX_PATH) { ok = FALSE; continue; }
                path[n] = '\\';
                lstrcpyW(path + n + 1, fd.cFileName);
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    if (!(flags & ADN_DONT_DEL_SUBDIRS) && !remove_tree(path, flags, FALSE)) ok = FALSE;
                } else {
                    SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL);
                    if (!DeleteFileW(path)) ok = FALSE;
                }
                path[n] = 0;
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    if (top && (flags & ADN_DONT_DEL_DIR)) return ok;
    SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL);
    return RemoveDirectoryW(path) && ok;
}

ADVPACK HRESULT WINAPI DelNodeW(LPCWSTR file, DWORD flags)
{
    WCHAR path[MAX_PATH];
    if (!file || !file[0] || lstrlenW(file) >= MAX_PATH) return E_INVALIDARG_;
    if (file[0] == '\\' && file[1] == '\\' && !(flags & ADN_DEL_UNC_PATHS)) return E_FAIL_;
    lstrcpyW(path, file);
    int n = lstrlenW(path);
    while (n > 3 && path[n - 1] == '\\') path[--n] = 0;
    return remove_tree(path, flags, TRUE) ? S_OK_ : E_FAIL_;
}

ADVPACK HRESULT WINAPI DelNodeA(LPCSTR file, DWORD flags)
{
    WCHAR w[MAX_PATH];
    if (!file || !MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH)) return E_INVALIDARG_;
    return DelNodeW(w, flags);
}

/* rundll32 advpack.dll,DelNodeRunDLL32 "path[,flags]" */
ADVPACK HRESULT WINAPI DelNodeRunDLL32W(HWND hwnd, HINSTANCE inst, LPWSTR cmd, INT show)
{
    (void)hwnd; (void)inst; (void)show;
    WCHAR path[MAX_PATH];
    DWORD flags = 0;
    if (!cmd) return E_INVALIDARG_;
    while (*cmd == ' ') cmd++;
    BOOL quoted = *cmd == '"';
    if (quoted) cmd++;
    int n = 0;
    for (; *cmd && n < MAX_PATH - 1; cmd++) {
        if (quoted ? *cmd == '"' : *cmd == ',') break;
        path[n++] = *cmd;
    }
    path[n] = 0;
    if (quoted && *cmd == '"') cmd++;
    while (*cmd == ' ' || *cmd == ',') cmd++;
    while (*cmd >= '0' && *cmd <= '9') flags = flags * 10 + (DWORD)(*cmd++ - '0');
    while (n && path[n - 1] == ' ') path[--n] = 0;
    return DelNodeW(path, flags);
}

ADVPACK HRESULT WINAPI DelNodeRunDLL32A(HWND hwnd, HINSTANCE inst, LPSTR cmd, INT show)
{
    WCHAR w[MAX_PATH * 2];
    if (!cmd || !MultiByteToWideChar(CP_ACP, 0, cmd, -1, w, MAX_PATH * 2)) return E_INVALIDARG_;
    return DelNodeRunDLL32W(hwnd, inst, w, show);
}

/* -----------------------------------------------------------------------
 * GetVersionFromFile(Ex): the file version (or, @version FALSE, the
 * language and code page) from a file's version resource
 * ----------------------------------------------------------------------- */
typedef struct {
    DWORD dwSignature, dwStrucVersion, dwFileVersionMS, dwFileVersionLS, dwProductVersionMS, dwProductVersionLS;
    DWORD dwFileFlagsMask, dwFileFlags, dwFileOS, dwFileType, dwFileSubtype, dwFileDateMS, dwFileDateLS;
} FixedInfo;

static BOOL fixed_info(const WCHAR *path, FixedInfo *out, DWORD *lang)
{
    HMODULE m = LoadLibraryExW(path, NULL, LOAD_LIBRARY_AS_DATAFILE);
    if (!m) return FALSE;
    BOOL ok = FALSE;
    HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16));
    HGLOBAL g = r ? LoadResource(m, r) : NULL;
    const BYTE *p = g ? LockResource(g) : NULL;
    DWORD size = r ? SizeofResource(m, r) : 0;
    /* VS_VERSION_INFO: the fixed part follows the key, 32-bit aligned */
    for (DWORD i = 0; p && i + sizeof(FixedInfo) <= size; i += 4) {
        DWORD sig;
        memcpy(&sig, p + i, 4);
        if (sig != 0xFEEF04BDu) continue;
        memcpy(out, p + i, sizeof(FixedInfo));
        ok = TRUE;
        break;
    }
    /* the first Translation entry: language and code page */
    if (ok && lang) {
        *lang = 0;
        static const WCHAR key[] = L"Translation";
        for (DWORD i = 0; i + sizeof(key) + 8 <= size; i += 2) {
            if (memcmp(p + i, key, sizeof(key))) continue;
            DWORD j = (i + sizeof(key) + 3) & ~3u;
            WORD lg, cp;
            memcpy(&lg, p + j, 2);
            memcpy(&cp, p + j + 2, 2);
            *lang = (DWORD)lg << 16 | cp;
            break;
        }
    }
    FreeLibrary(m);
    return ok;
}

ADVPACK HRESULT WINAPI GetVersionFromFileExW(LPCWSTR file, LPDWORD ms, LPDWORD ls, BOOL version)
{
    FixedInfo fi;
    DWORD lang = 0;
    if (!ms || !ls) return E_INVALIDARG_;
    *ms = *ls = 0;
    if (!file || !fixed_info(file, &fi, &lang)) return S_OK_;
    if (version) { *ms = fi.dwFileVersionMS; *ls = fi.dwFileVersionLS; }
    else { *ms = lang >> 16; *ls = lang & 0xFFFF; }
    return S_OK_;
}

ADVPACK HRESULT WINAPI GetVersionFromFileExA(LPCSTR file, LPDWORD ms, LPDWORD ls, BOOL version)
{
    WCHAR w[MAX_PATH];
    if (file && !MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH)) return E_INVALIDARG_;
    return GetVersionFromFileExW(file ? w : NULL, ms, ls, version);
}

/* (the plain form looks the file up as given: a name alone is searched
 * the way LoadLibrary searches) */
ADVPACK HRESULT WINAPI GetVersionFromFileW(LPCWSTR file, LPDWORD ms, LPDWORD ls, BOOL version)
{
    return GetVersionFromFileExW(file, ms, ls, version);
}

ADVPACK HRESULT WINAPI GetVersionFromFileA(LPCSTR file, LPDWORD ms, LPDWORD ls, BOOL version)
{
    return GetVersionFromFileExA(file, ms, ls, version);
}
