/*
 * sys.c — see sys.h
 */
#include <windows.h>
#include <winhttp.h>
#include <winternl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "sys.h"
#include "ask.h"
#include "../appstore/install.h"

#ifndef ERROR_SHARING_VIOLATION
#define ERROR_SHARING_VIOLATION 32
#endif
#ifndef ERROR_BAD_EXE_FORMAT
#define ERROR_BAD_EXE_FORMAT 193
#endif
#define PROCESS_VM_OPERATION      0x0008
#define PROCESS_VM_READ           0x0010
#define PROCESS_VM_WRITE          0x0020
#define PROCESS_QUERY_INFORMATION 0x0400
BOOL WINAPI QueryFullProcessImageNameW(HANDLE p, DWORD flags, LPWSTR out, PDWORD n);
BOOL WINAPI ReadProcessMemory(HANDLE p, LPCVOID base, LPVOID buf, SIZE_T n, SIZE_T *done);
BOOL WINAPI WriteProcessMemory(HANDLE p, LPVOID base, LPCVOID buf, SIZE_T n, SIZE_T *done);

#define FOLDER "\\Windows\\AppStore\\"      /* on C: */

static WCHAR *wide(const char *s, WCHAR *out, int cap)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap)) out[cap - 1] = 0;
    return out;
}

/* -----------------------------------------------------------------------
 * Fetching
 * ----------------------------------------------------------------------- */
typedef struct {
    CRITICAL_SECTION lock;
    Fetch     now;                          /* (under the lock) */
    bool      dropped;                      /* FetchEnd came first: the thread stops */
    volatile LONG users;                    /* the App Store and the thread: the last one frees it */
    char     *data;                         /* the body in memory */
    size_t    cap;
    unsigned  max;
    char      file[MAX_PATH], part[MAX_PATH + 8];
    WCHAR     w[2300], path[1100], extra[1100];   /* (large for a thread's stack) */
    char      url[];
} Job;

static bool dropped(Job *j)
{
    EnterCriticalSection(&j->lock);
    bool d = j->dropped;
    LeaveCriticalSection(&j->lock);
    return d;
}

static void job_done(Job *j)
{
    if (InterlockedDecrement(&j->users)) return;
    DeleteCriticalSection(&j->lock);
    free(j->data);
    free(j);
}

/* WinHTTP's error in words; @again: another try may work */
static const char *why(DWORD e, bool *again)
{
    *again = true;
    switch (e) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "no answer from the name server";
    case ERROR_WINHTTP_CANNOT_CONNECT:    return "could not connect";
    case ERROR_WINHTTP_TIMEOUT:           return "timed out";
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: return "unreadable response";
    }
    *again = false;
    switch (e) {
    case ERROR_WINHTTP_SECURE_FAILURE: case ERROR_WINHTTP_SECURE_INVALID_CA:
    case ERROR_WINHTTP_SECURE_CERT_CN_INVALID: case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID:
        return "the server's certificate is not trusted";
    case ERROR_WINHTTP_REDIRECT_FAILED:   return "bad redirect";
    case ERROR_WINHTTP_INVALID_URL: case ERROR_WINHTTP_UNRECOGNIZED_SCHEME: return "bad download address";
    case ERROR_NOT_ENOUGH_MEMORY:         return "out of memory";
    }
    *again = true;
    return "connection lost";
}

static bool fail(Fetch *f, const char *text, bool again)
{
    snprintf(f->error, sizeof(f->error), "%s", text);
    f->state = FETCH_FAILED;
    f->again = again;
    return false;
}
static bool fail_http(Fetch *f)
{
    bool again;
    const char *text = why(GetLastError(), &again);
    return fail(f, text, again);
}

/* The file being written: beside its place, under a name of its own (an
 * earlier fetch of it that was given up may still have the first one open) */
static HANDLE part_open(Job *j)
{
    for (int i = 0; i < 4; i++) {
        snprintf(j->part, sizeof(j->part), "%s.part%c", j->file, i ? '0' + i : 0);
        HANDLE h = CreateFileA(j->part, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) return h;
        if (GetLastError() != ERROR_SHARING_VIOLATION) break;
    }
    return INVALID_HANDLE_VALUE;
}

static bool room_for(const char *file, ULONGLONG n)
{
    char root[4] = { file[0], ':', '\\', 0 };
    ULARGE_INTEGER avail;
    return !GetDiskFreeSpaceExA(root, &avail, NULL, NULL) || avail.QuadPart > n;
}

/* The host the request went to in the end */
static void note_host(Job *j, HINTERNET r, Fetch *f)
{
    WCHAR host[128];
    DWORD n = sizeof(j->w);
    URL_COMPONENTS uc = { sizeof(uc) };
    uc.lpszHostName = host; uc.dwHostNameLength = 128;
    if (WinHttpQueryOption(r, WINHTTP_OPTION_URL, j->w, &n) && WinHttpCrackUrl(j->w, 0, 0, &uc))
        WideCharToMultiByte(CP_UTF8, 0, host, -1, f->host, sizeof(f->host), NULL, NULL);
}

/* The body of an answered request, into @h or the job's memory */
static bool body(Job *j, HINTERNET r, HANDLE h, Fetch *f)
{
    DWORD total = 0, n = sizeof(total), avail, got;
    WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, 0, &total, &n, 0);
    if (j->max && total > j->max) return fail(f, "the file is too large", false);
    if (h != INVALID_HANDLE_VALUE && !room_for(j->file, total)) return fail(f, "not enough space on drive C:", false);
    char *buf = malloc(64 * 1024);
    if (!buf) return fail(f, "out of memory", false);
    bool ok = true;
    while (ok) {
        if (dropped(j)) { ok = fail(f, "cancelled", false); break; }
        if (!WinHttpQueryDataAvailable(r, &avail)) { ok = fail_http(f); break; }
        if (!avail) break;
        if (!WinHttpReadData(r, buf, avail > 64 * 1024 ? 64 * 1024 : avail, &got)) { ok = fail_http(f); break; }
        if (!got) break;
        f->got += got;
        if (j->max && f->got > j->max) { ok = fail(f, "the file is too large", false); break; }
        if (h != INVALID_HANDLE_VALUE) {
            DWORD wrote = 0;
            if (!WriteFile(h, buf, got, &wrote, NULL) || wrote != got)
                ok = fail(f, GetLastError() == ERROR_DISK_FULL || !room_for(j->file, 1u << 20)
                             ? "not enough space on drive C:" : "could not save the file", false);
        } else {
            if (f->len + (size_t)got + 1 > j->cap) {
                size_t cap = (f->len + (size_t)got + 1) * 2;
                char *d = realloc(j->data, cap);
                if (!d) { ok = fail(f, "out of memory", false); break; }
                j->data = d; j->cap = cap;
            }
            memcpy(j->data + f->len, buf, got);
            f->len += got;
            j->data[f->len] = 0;
        }
        EnterCriticalSection(&j->lock);
        j->now.got = f->got;
        LeaveCriticalSection(&j->lock);
    }
    free(buf);
    if (ok && total && f->got < total) return fail(f, "connection lost", true);
    return ok;
}

static void fetch(Job *j, Fetch *f)
{
    WCHAR host[128];
    URL_COMPONENTS uc = { sizeof(uc) };
    uc.lpszHostName = host; uc.dwHostNameLength = 128;
    uc.lpszUrlPath = j->path; uc.dwUrlPathLength = 1100;
    uc.lpszExtraInfo = j->extra; uc.dwExtraInfoLength = 1100;
    HINTERNET s = WinHttpOpen(L"NovaOS App Store", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, 0, 0, 0), c = NULL, r = NULL;
    HANDLE h = INVALID_HANDLE_VALUE;
    DWORD status = 0, n = sizeof(status);
    if (!s || !WinHttpCrackUrl(wide(j->url, j->w, 2300), 0, 0, &uc) || wcslen(j->path) + wcslen(j->extra) >= 1100) {
        fail(f, "bad download address", false);
        goto out;
    }
    wcscat(j->path, j->extra);
    WideCharToMultiByte(CP_UTF8, 0, host, -1, f->host, sizeof(f->host), NULL, NULL);
    EnterCriticalSection(&j->lock);
    strcpy(j->now.host, f->host);
    LeaveCriticalSection(&j->lock);
    c = WinHttpConnect(s, host, uc.nPort, 0);
    r = c ? WinHttpOpenRequest(c, L"GET", j->path, 0, 0, 0, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : NULL;
    if (!r || !WinHttpSendRequest(r, L"Accept: */*\r\n", (DWORD)-1, NULL, 0, 0, 0) || !WinHttpReceiveResponse(r, 0)) {
        fail_http(f);
        if (r) note_host(j, r, f);
        goto out;
    }
    note_host(j, r, f);
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, 0, &status, &n, 0);
    f->status = (int)status;
    if (status == 200) {
        if (j->file[0] && (h = part_open(j)) == INVALID_HANDLE_VALUE) { fail(f, "could not save the file", false); goto out; }
        if (!body(j, r, h, f)) goto out;
    } else if (status >= 300 && status < 400) {
        fail(f, "too many redirects", false);
        goto out;
    }
    f->state = FETCH_DONE;
out:
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    if (h == INVALID_HANDLE_VALUE) return;
    CloseHandle(h);
    if (f->state == FETCH_DONE && !dropped(j)) {
        if (MoveFileExA(j->part, j->file, MOVEFILE_REPLACE_EXISTING)) return;
        fail(f, "could not save the file", false);
    }
    DeleteFileA(j->part);
}

static DWORD WINAPI fetch_thread(LPVOID p)
{
    Job *j = p;
    Fetch f = { 0 };
    fetch(j, &f);
    f.data = f.len ? j->data : "";
    EnterCriticalSection(&j->lock);
    j->now = f;
    LeaveCriticalSection(&j->lock);
    job_done(j);
    return 0;
}

void *FetchStart(const char *url, const char *file, unsigned max)
{
    size_t n = strlen(url) + 1;
    Job *j = calloc(1, sizeof(*j) + n);
    if (!j) return NULL;
    memcpy(j->url, url, n);
    snprintf(j->file, sizeof(j->file), "%s", file ? file : "");
    j->max = max;
    j->users = 2;
    InitializeCriticalSection(&j->lock);
    HANDLE t = CreateThread(NULL, 0, fetch_thread, j, 0, NULL);
    if (!t) { j->users = 1; job_done(j); return NULL; }
    CloseHandle(t);
    return j;
}

void FetchLook(void *fetch, Fetch *out)
{
    Job *j = fetch;
    EnterCriticalSection(&j->lock);
    *out = j->now;
    LeaveCriticalSection(&j->lock);
}

void FetchEnd(void *fetch)
{
    Job *j = fetch;
    if (!j) return;
    EnterCriticalSection(&j->lock);
    j->dropped = true;
    LeaveCriticalSection(&j->lock);
    job_done(j);
}

/* -----------------------------------------------------------------------
 * Programs
 * ----------------------------------------------------------------------- */
static bool elevated(HANDLE process)
{
    HANDLE t;
    DWORD up = 0, n;
    if (!OpenProcessToken(process, TOKEN_QUERY, &t)) return false;
    bool ok = GetTokenInformation(t, TokenElevation, &up, sizeof(up), &n) && up;
    CloseHandle(t);
    return ok;
}

bool SysIsAdmin(void)
{
    static int admin = -1;                  /* (a program's token does not change) */
    if (admin < 0) admin = elevated(GetCurrentProcess());
    return admin;
}

void *SysStart(const char *exe, const char *cmd, const char *dir, bool hidden, char *why, int cap)
{
    WCHAR e[MAX_PATH], d[MAX_PATH], c[2048];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (CreateProcessW(wide(exe, e, MAX_PATH), wide(cmd, c, 2048), NULL, NULL, FALSE, hidden ? CREATE_NO_WINDOW : 0,
                       NULL, dir ? wide(dir, d, MAX_PATH) : NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        return pi.hProcess;
    }
    DWORD err = GetLastError();
    const char *text = err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ? "its file is missing"
                     : err == ERROR_BAD_EXE_FORMAT ? "it is not a program for this PC"
                     : err == ERROR_ACCESS_DENIED ? "access is denied"
                     : err == ERROR_NOT_ENOUGH_MEMORY ? "out of memory" : NULL;
    if (text) snprintf(why, (size_t)cap, "%s", text);
    else snprintf(why, (size_t)cap, "error %lu", (unsigned long)err);
    return NULL;
}

bool SysEnded(void *run, unsigned *code, char *why, int cap)
{
    DWORD c = 0;
    if (WaitForSingleObject(run, 0) != WAIT_OBJECT_0) return false;
    GetExitCodeProcess(run, &c);
    CloseHandle(run);
    *code = c;
    if (c >= 0xC0000000u && c < 0xD0000000u) snprintf(why, (size_t)cap, "crashed (0x%08X)", (unsigned)c);
    else why[0] = 0;
    return true;
}

void SysLetGo(void *run) { CloseHandle(run); }

typedef struct {                            /* SHELLEXECUTEINFOW */
    DWORD cbSize; ULONG fMask; HWND hwnd; LPCWSTR lpVerb, lpFile, lpParameters, lpDirectory; int nShow; HINSTANCE hInstApp;
    LPVOID lpIDList; LPCWSTR lpClass; HKEY hkeyClass; DWORD dwHotKey; HANDLE hIcon, hProcess;
} ShellExec;
__declspec(dllimport) BOOL WINAPI ShellExecuteExW(ShellExec *info);

bool SysAgainAsAdmin(const char *args)
{
    WCHAR exe[MAX_PATH], a[512];
    ShellExec x;
    memset(&x, 0, sizeof(x));
    x.cbSize = sizeof(x);
    x.lpVerb = L"runas";
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    x.lpFile = exe;
    x.lpParameters = wide(args, a, 512);
    x.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&x);
}

bool SysOnline(void) { return (NtNovaSockCtl(0, 15, 0, NULL) & 1) != 0; }   /* (as InternetGetConnectedState asks) */

/* -----------------------------------------------------------------------
 * The App Store's folder
 * ----------------------------------------------------------------------- */
static void shared_path(const char *name, char out[MAX_PATH]) { snprintf(out, MAX_PATH, "C:" FOLDER "%s", name); }
static bool own_path(const char *name, char out[MAX_PATH])
{
    char base[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", base, sizeof(base));
    if (SysIsAdmin() || !n || n >= sizeof(base)) return false;
    snprintf(out, MAX_PATH, "%s\\NovaOS\\AppStore\\%s", base, name);
    return true;
}

/* The file to read: this user's own copy when it is the newer one */
static bool find(const char *name, char out[MAX_PATH])
{
    char own[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA a, b;
    shared_path(name, out);
    bool there = GetFileAttributesExA(out, GetFileExInfoStandard, &a) && !(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    if (!own_path(name, own) || !GetFileAttributesExA(own, GetFileExInfoStandard, &b)) return there;
    if (there && CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime) > 0) return true;
    strcpy(out, own);
    return true;
}

bool SysHas(const char *name) { char p[MAX_PATH]; return find(name, p); }

char *SysLoad(const char *name, unsigned max, unsigned *len)
{
    char p[MAX_PATH];
    LARGE_INTEGER size;
    if (!find(name, p)) return NULL;
    HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    char *d = GetFileSizeEx(h, &size) && size.QuadPart <= max ? malloc((size_t)size.QuadPart + 1) : NULL;
    DWORD got = 0;
    if (d && (!ReadFile(h, d, (DWORD)size.QuadPart, &got, NULL) || got != size.QuadPart)) { free(d); d = NULL; }
    CloseHandle(h);
    if (d) { d[got] = 0; *len = got; }
    return d;
}

bool SysSave(const char *name, const void *data, unsigned len)
{
    char p[MAX_PATH];
    if (!own_path(name, p)) shared_path(name, p);
    return save_file(p, data, len);
}

void SysDrop(const char *name)
{
    char p[MAX_PATH];
    if (!own_path(name, p)) shared_path(name, p);
    DeleteFileA(p);
}

void SysPrune(const char *dir, bool (*keep)(const char *name))
{
    char p[MAX_PATH], pat[MAX_PATH + 4], f[MAX_PATH];
    WIN32_FIND_DATAA fd;
    if (!own_path(dir, p)) shared_path(dir, p);
    snprintf(pat, sizeof(pat), "%s\\*", p);
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || keep(fd.cFileName)) continue;
        snprintf(f, sizeof(f), "%s\\%s", p, fd.cFileName);
        DeleteFileA(f);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

/* -----------------------------------------------------------------------
 * store.exe's commands
 * ----------------------------------------------------------------------- */
bool SysCommand(const char *what, SysAsker *who, char *cmd, int cap)
{
    if (sscanf(what, "?%u %llx", &who->pid, &who->at) != 2) return false;
    HANDLE p = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, who->pid);
    if (!p) return false;
    WCHAR exe[MAX_PATH], sys[MAX_PATH];
    DWORD n = MAX_PATH;
    StoreAsk ask;
    SIZE_T got = 0;
    GetSystemDirectoryW(sys, MAX_PATH);
    wcscat(sys, L"\\store.exe");
    bool may = !SysIsAdmin() || elevated(p);         /* change programs, with this one's rights */
    bool ok = QueryFullProcessImageNameW(p, 0, exe, &n) && !_wcsicmp(exe, sys) &&
              ReadProcessMemory(p, (LPCVOID)(ULONG_PTR)who->at, &ask, sizeof(ask), &got) && got == sizeof(ask) &&
              ask.magic == STORE_ASK_MAGIC;
    CloseHandle(p);
    if (!ok) return false;
    ask.cmd[sizeof(ask.cmd) - 1] = 0;
    if (!may && strchr(ask.cmd, ' ')) return false;  /* "install NAME": the ones about a program */
    snprintf(cmd, (size_t)cap, "%s", ask.cmd);
    return true;
}

void SysAnswer(const SysAsker *who, const char *text)
{
    char out[sizeof(((StoreAsk *)0)->answer)];
    memset(out, 0, sizeof(out));
    snprintf(out, sizeof(out), "%s", text);
    HANDLE p = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_WRITE, FALSE, who->pid);
    if (!p) return;
    WriteProcessMemory(p, (LPVOID)(ULONG_PTR)(who->at + offsetof(StoreAsk, answer)), out, sizeof(out), NULL);
    CloseHandle(p);
}
