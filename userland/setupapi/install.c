/*
 * setupapi.dll — installing from an INF's install section, file queues and
 * cabinets: what an application's own setup asks of SetupAPI, as the
 * DirectX End-User Runtimes' DXSETUP does for each library it installs.
 *
 *   SetupIterateCabinet          the files of a cabinet, through
 *                                cabinet.dll's FDI: the caller's callback
 *                                says where each one goes (or to skip it)
 *   SetupInstallFromInfSection   an install section's CopyFiles, DelFiles
 *                                and RenFiles (SPINST_FILES), DelReg and
 *                                AddReg (SPINST_REGISTRY) and RegisterDlls
 *                                (SPINST_REGSVR): files come from the
 *                                source root (default: the INF's folder)
 *                                and go to their DestinationDirs folder
 *   SetupOpenFileQueue, SetupDefaultQueueCallback
 *                                a queue handle and the callback's
 *                                answers with nobody to ask: go ahead,
 *                                overwrite, skip what cannot be done
 *   SetupGetInfInformation       an INF's style and its [Version] section
 *   Setup(Un)RegisterOsComponent, SetupQueryRegisteredOsComponent
 *                                the "exception package" records a
 *                                redistributable keeps of what it put in
 *                                the system folders
 *
 * NovaOS's own system libraries are kept: a library in the Windows folder
 * with no version resource is one NovaOS built (Windows' own and every
 * redistributable's have one), and an install section that would replace
 * it leaves it as it is, as Windows Resource Protection keeps Windows'
 * files (DirectX's XAudio2 2.7 and XInput 1.3 are NovaOS's own).
 */
#include "inf.h"
#include <fdi.h>

#define SETUPAPI __declspec(dllexport)

/* (kernel32's; NovaOS's windows.h does not declare them) */
__declspec(dllimport) void WINAPI OutputDebugStringW(LPCWSTR s);
__declspec(dllimport) BOOL WINAPI DosDateTimeToFileTime(WORD date, WORD time, LPFILETIME ft);
__declspec(dllimport) BOOL WINAPI LocalFileTimeToFileTime(const FILETIME *local, LPFILETIME ft);

/* SetupAPI's structures: packed to 1 byte on 32-bit Windows (setupapi.h) */
#ifdef _WIN64
#pragma pack(push, 8)
#else
#pragma pack(push, 1)
#endif
typedef struct { LPCSTR CabinetPath, CabinetFile, DiskName; USHORT SetId, CabinetNumber; } CABINET_INFO_A_;
typedef struct { LPCWSTR CabinetPath, CabinetFile, DiskName; USHORT SetId, CabinetNumber; } CABINET_INFO_W_;
typedef struct {
    LPCSTR NameInCabinet;
    DWORD FileSize, Win32Error;
    WORD DosDate, DosTime, DosAttribs;
    CHAR FullTargetName[MAX_PATH];
} FILE_IN_CABINET_INFO_A_;
typedef struct {
    LPCWSTR NameInCabinet;
    DWORD FileSize, Win32Error;
    WORD DosDate, DosTime, DosAttribs;
    WCHAR FullTargetName[MAX_PATH];
} FILE_IN_CABINET_INFO_W_;
typedef struct { LPCSTR Target, Source; UINT Win32Error; DWORD Flags; } FILEPATHS_A_;
typedef struct { LPCWSTR Target, Source; UINT Win32Error; DWORD Flags; } FILEPATHS_W_;
typedef struct { DWORD InfStyle, InfCount; BYTE VersionData[1]; } SP_INF_INFORMATION_;
#pragma pack(pop)

typedef UINT (CALLBACK *PSP_FILE_CALLBACK_)(PVOID ctx, UINT notification, UINT_PTR p1, UINT_PTR p2);

#define SPFILENOTIFY_STARTQUEUE      0x01
#define SPFILENOTIFY_ENDQUEUE        0x02
#define SPFILENOTIFY_STARTSUBQUEUE   0x03
#define SPFILENOTIFY_ENDSUBQUEUE     0x04
#define SPFILENOTIFY_STARTDELETE     0x05
#define SPFILENOTIFY_ENDDELETE       0x06
#define SPFILENOTIFY_DELETEERROR     0x07
#define SPFILENOTIFY_STARTRENAME     0x08
#define SPFILENOTIFY_ENDRENAME       0x09
#define SPFILENOTIFY_RENAMEERROR     0x0A
#define SPFILENOTIFY_STARTCOPY       0x0B
#define SPFILENOTIFY_ENDCOPY         0x0C
#define SPFILENOTIFY_COPYERROR       0x0D
#define SPFILENOTIFY_NEEDMEDIA       0x0E
#define SPFILENOTIFY_QUEUESCAN       0x0F
#define SPFILENOTIFY_CABINETINFO     0x10
#define SPFILENOTIFY_FILEINCABINET   0x11
#define SPFILENOTIFY_NEEDNEWCABINET  0x12
#define SPFILENOTIFY_FILEEXTRACTED   0x13
#define SPFILENOTIFY_FILEOPDELAYED   0x14
#define SPFILENOTIFY_LANGMISMATCH    0x00010000
#define SPFILENOTIFY_TARGETEXISTS    0x00020000
#define SPFILENOTIFY_TARGETNEWER     0x00040000
#define FILEOP_COPY   0
#define FILEOP_RENAME 1
#define FILEOP_DELETE 2
#define FILEOP_ABORT  0
#define FILEOP_DOIT   1
#define FILEOP_SKIP   2
#define FILEOP_NEWPATH 4

#define SPINST_INIFILES  0x002
#define SPINST_REGISTRY  0x004
#define SPINST_FILES     0x010
#define SPINST_REGSVR    0x040
#define SPINST_UNREGSVR  0x080

#define INF_STYLE_OLDNT 0x1
#define INF_STYLE_WIN4  0x2
#define INFINFO_INF_SPEC_IS_HINF        1
#define INFINFO_INF_NAME_IS_ABSOLUTE    2
#define INFINFO_DEFAULT_SEARCH          3
#define INFINFO_REVERSE_DEFAULT_SEARCH  4
#define INFINFO_INF_PATH_LIST_SEARCH    5

#define ERROR_INVALID_DATA_ 13
#define ERROR_SECTION_NOT_FOUND_ 0xE0000101
#define ERROR_FILE_NOT_FOUND_ 2

/* (setupapi links no C runtime) */
static void *alloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void release(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
static WCHAR *wide(const char *s)
{
    if (!s) return NULL;
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    WCHAR *w = alloc((SIZE_T)(n ? n : 1) * sizeof(WCHAR));
    if (w && n) MultiByteToWideChar(CP_ACP, 0, s, -1, w, n);
    return w;
}
static char *narrow(const WCHAR *s)
{
    if (!s) return NULL;
    int n = WideCharToMultiByte(CP_ACP, 0, s, -1, NULL, 0, NULL, NULL);
    char *a = alloc((SIZE_T)(n ? n : 1));
    if (a && n) WideCharToMultiByte(CP_ACP, 0, s, -1, a, n, NULL, NULL);
    return a;
}

static DWORD number(const WCHAR *s)
{
    DWORD v = 0;
    while (*s == ' ') s++;
    if (s[0] == '0' && (s[1] | 0x20) == 'x') {
        for (s += 2;; s++) {
            int d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 0x20) >= 'a' && (*s | 0x20) <= 'f' ? (*s | 0x20) - 'a' + 10 : -1;
            if (d < 0) return v;
            v = v * 16 + (DWORD)d;
        }
    }
    while (*s >= '0' && *s <= '9') v = v * 10 + (DWORD)(*s++ - '0');
    return v;
}

static void log_line(const WCHAR *what, const WCHAR *a, const WCHAR *b)
{
    WCHAR m[3 * MAX_PATH + 64];
    lstrcpyW(m, L"[setupapi] ");
    lstrcatW(m, what);
    if (a) { lstrcatW(m, L" "); lstrcatW(m, a); }
    if (b) { lstrcatW(m, L" -> "); lstrcatW(m, b); }
    lstrcatW(m, L"\n");
    OutputDebugStringW(m);
}

/* -----------------------------------------------------------------------
 * File queues and the default callback
 * ----------------------------------------------------------------------- */
#define QUEUE_MAGIC 0x51465053u                 /* "SPFQ" */
typedef struct { DWORD magic; } Queue;

SETUPAPI HANDLE WINAPI SetupOpenFileQueue(void)
{
    Queue *q = alloc(sizeof(Queue));
    if (!q) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return INVALID_HANDLE_VALUE; }
    q->magic = QUEUE_MAGIC;
    return q;
}

SETUPAPI BOOL WINAPI SetupCloseFileQueue(HANDLE h)
{
    Queue *q = h;
    if (!q || q == INVALID_HANDLE_VALUE || q->magic != QUEUE_MAGIC) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    q->magic = 0;
    release(q);
    return TRUE;
}

/* The default queue callback's context: nothing to keep, since there is
 * nobody to show progress or ask; any value works as the context */
SETUPAPI PVOID WINAPI SetupInitDefaultQueueCallbackEx(HWND owner, HWND progress, UINT msg, DWORD reserved1, PVOID reserved2)
{
    (void)owner; (void)progress; (void)msg; (void)reserved1; (void)reserved2;
    return alloc(sizeof(DWORD));
}
SETUPAPI PVOID WINAPI SetupInitDefaultQueueCallback(HWND owner) { return SetupInitDefaultQueueCallbackEx(owner, NULL, 0, 0, NULL); }
SETUPAPI void WINAPI SetupTermDefaultQueueCallback(PVOID ctx) { release(ctx); }

/* The answers a person would most often give: go on, copy over what is
 * there, skip a file that cannot be copied or deleted */
static UINT default_answer(UINT notification)
{
    switch (notification & 0xFFFF) {
    case SPFILENOTIFY_STARTQUEUE:
    case SPFILENOTIFY_STARTSUBQUEUE:
        return TRUE;
    case SPFILENOTIFY_STARTDELETE:
    case SPFILENOTIFY_STARTRENAME:
    case SPFILENOTIFY_STARTCOPY:
    case SPFILENOTIFY_NEEDMEDIA:
        return FILEOP_DOIT;
    case SPFILENOTIFY_DELETEERROR:
    case SPFILENOTIFY_RENAMEERROR:
    case SPFILENOTIFY_COPYERROR:
    case SPFILENOTIFY_FILEINCABINET:
        return FILEOP_SKIP;
    case 0:
        if (notification & (SPFILENOTIFY_TARGETEXISTS | SPFILENOTIFY_TARGETNEWER | SPFILENOTIFY_LANGMISMATCH)) return TRUE;
        return 0;
    default:
        return 0;                               /* the END notifications: NO_ERROR */
    }
}
SETUPAPI UINT WINAPI SetupDefaultQueueCallbackW(PVOID ctx, UINT notification, UINT_PTR p1, UINT_PTR p2)
{
    (void)ctx; (void)p1; (void)p2;
    return default_answer(notification);
}
SETUPAPI UINT WINAPI SetupDefaultQueueCallbackA(PVOID ctx, UINT notification, UINT_PTR p1, UINT_PTR p2)
{
    (void)ctx; (void)p1; (void)p2;
    return default_answer(notification);
}

/* -----------------------------------------------------------------------
 * SetupIterateCabinet
 * ----------------------------------------------------------------------- */
typedef struct {
    PSP_FILE_CALLBACK_ cb;
    PVOID ctx;
    BOOL ansi;
    WCHAR cabinet[MAX_PATH];                    /* the whole path */
    WCHAR target[MAX_PATH];                     /* the file being written */
    WCHAR name[MAX_PATH];                       /* its name in the cabinet */
    DWORD error;
    BOOL aborted;
} Iter;

static FNALLOC(fdi_alloc) { return HeapAlloc(GetProcessHeap(), 0, cb ? cb : 1); }
static FNFREE(fdi_free) { if (pv) HeapFree(GetProcessHeap(), 0, pv); }
static FNOPEN(fdi_open)
{
    (void)pmode;
    BOOL write = (oflag & 3) != 0;              /* _O_WRONLY 1, _O_RDWR 2 */
    HANDLE h = CreateFileA(pszFile, write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ, NULL,
                           write ? CREATE_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    return h == INVALID_HANDLE_VALUE ? -1 : (INT_PTR)h;
}
static FNREAD(fdi_read) { DWORD got = 0; return ReadFile((HANDLE)hf, pv, cb, &got, NULL) ? got : (UINT)-1; }
static FNWRITE(fdi_write) { DWORD put = 0; return WriteFile((HANDLE)hf, pv, cb, &put, NULL) ? put : (UINT)-1; }
static FNCLOSE(fdi_close) { return CloseHandle((HANDLE)hf) ? 0 : -1; }
static FNSEEK(fdi_seek) { return (long)SetFilePointer((HANDLE)hf, dist, NULL, (DWORD)seektype); }

/* The folders @path's file lives in, made as needed */
static void make_parents(WCHAR *path)
{
    for (WCHAR *s = path + 3; *s; s++) {
        if (*s != '\\' && *s != '/') continue;
        WCHAR c = *s;
        *s = 0;
        CreateDirectoryW(path, NULL);
        *s = c;
    }
}

static UINT call(Iter *it, UINT n, const void *pa, const void *pw, UINT_PTR p2a, UINT_PTR p2w)
{
    return it->cb(it->ctx, n, (UINT_PTR)(it->ansi ? pa : pw), it->ansi ? p2a : p2w);
}

static FNFDINOTIFY(iter_notify)
{
    Iter *it = pfdin->pv;
    char *cab_a = narrow(it->cabinet);
    INT_PTR r = 0;
    switch (fdint) {
    case fdintCABINET_INFO: {
        WCHAR *p = wide(pfdin->psz3), *f = wide(pfdin->psz1), *d = wide(pfdin->psz2);
        CABINET_INFO_A_ a = { pfdin->psz3, pfdin->psz1, pfdin->psz2, pfdin->setID, pfdin->iCabinet };
        CABINET_INFO_W_ w = { p, f, d, pfdin->setID, pfdin->iCabinet };
        UINT e = call(it, SPFILENOTIFY_CABINETINFO, &a, &w, 0, 0);
        release(p); release(f); release(d);
        if (e) { it->error = e; it->aborted = TRUE; r = -1; }
        break;
    }
    case fdintCOPY_FILE: {
        WCHAR *n = wide(pfdin->psz1);
        FILE_IN_CABINET_INFO_A_ a;
        FILE_IN_CABINET_INFO_W_ w;
        memset(&a, 0, sizeof(a));
        memset(&w, 0, sizeof(w));
        a.NameInCabinet = pfdin->psz1;
        w.NameInCabinet = n;
        a.FileSize = w.FileSize = (DWORD)pfdin->cb;
        a.DosDate = w.DosDate = pfdin->date;
        a.DosTime = w.DosTime = pfdin->time;
        a.DosAttribs = w.DosAttribs = pfdin->attribs;
        UINT op = call(it, SPFILENOTIFY_FILEINCABINET, &a, &w, (UINT_PTR)cab_a, (UINT_PTR)it->cabinet);
        if (op == FILEOP_DOIT) {
            if (it->ansi) MultiByteToWideChar(CP_ACP, 0, a.FullTargetName, -1, it->target, MAX_PATH);
            else lstrcpynW(it->target, w.FullTargetName, MAX_PATH);
            lstrcpynW(it->name, n ? n : L"", MAX_PATH);
            make_parents(it->target);
            HANDLE h = CreateFileW(it->target, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (h == INVALID_HANDLE_VALUE) {
                it->error = GetLastError();
                it->aborted = TRUE;
                r = -1;
            } else {
                r = (INT_PTR)h;
            }
        } else if (op == FILEOP_SKIP) {
            r = 0;
        } else {
            it->error = a.Win32Error ? a.Win32Error : w.Win32Error ? w.Win32Error : ERROR_CANCELLED;
            it->aborted = TRUE;
            r = -1;
        }
        release(n);
        break;
    }
    case fdintCLOSE_FILE_INFO: {
        FILETIME lt, ft;
        if (DosDateTimeToFileTime(pfdin->date, pfdin->time, &lt) && LocalFileTimeToFileTime(&lt, &ft))
            SetFileTime((HANDLE)pfdin->hf, &ft, NULL, &ft);
        CloseHandle((HANDLE)pfdin->hf);
        DWORD attrs = pfdin->attribs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE);
        if (attrs) SetFileAttributesW(it->target, attrs);
        char *t = narrow(it->target), *s = narrow(it->name);
        FILEPATHS_A_ a = { t, s, 0, 0 };
        FILEPATHS_W_ w = { it->target, it->name, 0, 0 };
        UINT e = call(it, SPFILENOTIFY_FILEEXTRACTED, &a, &w, 0, 0);
        release(t); release(s);
        if (e) { it->error = e; it->aborted = TRUE; r = -1; }
        else r = TRUE;
        break;
    }
    case fdintNEXT_CABINET:
        it->error = ERROR_FILE_NOT_FOUND_;      /* (cabinets spanning several files: not yet) */
        r = -1;
        break;
    default:
        break;
    }
    release(cab_a);
    return r;
}

static BOOL iterate(const WCHAR *cabinet, PSP_FILE_CALLBACK_ cb, PVOID ctx, BOOL ansi)
{
    if (!cabinet || !cb) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    Iter *it = alloc(sizeof(Iter));
    if (!it) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    it->cb = cb;
    it->ctx = ctx;
    it->ansi = ansi;
    if (!GetFullPathNameW(cabinet, MAX_PATH, it->cabinet, NULL)) lstrcpynW(it->cabinet, cabinet, MAX_PATH);
    /* FDI takes the folder (with its trailing '\') and the name apart */
    char *full = narrow(it->cabinet);
    char dir[MAX_PATH], name[MAX_PATH];
    int cut = 0;
    for (int i = 0; full && full[i]; i++) if (full[i] == '\\' || full[i] == '/') cut = i + 1;
    lstrcpynA(dir, full ? full : "", cut + 1);
    lstrcpynA(name, full ? full + cut : "", MAX_PATH);
    ERF erf;
    memset(&erf, 0, sizeof(erf));
    HFDI fdi = FDICreate(fdi_alloc, fdi_free, fdi_open, fdi_read, fdi_write, fdi_close, fdi_seek, cpuUNKNOWN, &erf);
    BOOL ok = FALSE;
    DWORD err = ERROR_INVALID_DATA_;
    if (fdi) {
        ok = FDICopy(fdi, name, dir, 0, iter_notify, NULL, it);
        if (!ok) err = it->error ? it->error : (erf.erfOper == 1 /* FDIERROR_CABINET_NOT_FOUND */ ? ERROR_FILE_NOT_FOUND_ : ERROR_INVALID_DATA_);
        FDIDestroy(fdi);
    }
    log_line(ok ? L"extracted" : L"could not extract", it->cabinet, NULL);
    release(full);
    release(it);
    SetLastError(ok ? 0 : err);
    return ok;
}

SETUPAPI BOOL WINAPI SetupIterateCabinetW(LPCWSTR cabinet, DWORD reserved, PSP_FILE_CALLBACK_ cb, PVOID ctx)
{
    (void)reserved;
    return iterate(cabinet, cb, ctx, FALSE);
}

SETUPAPI BOOL WINAPI SetupIterateCabinetA(LPCSTR cabinet, DWORD reserved, PSP_FILE_CALLBACK_ cb, PVOID ctx)
{
    (void)reserved;
    WCHAR *w = wide(cabinet);
    BOOL ok = iterate(w, cb, ctx, TRUE);
    DWORD e = GetLastError();
    release(w);
    SetLastError(e);
    return ok;
}

/* -----------------------------------------------------------------------
 * SetupGetInfInformation: the INF's style and a copy of its [Version]
 * section ("key=value" strings, then an empty one) after the file name
 * ----------------------------------------------------------------------- */
typedef struct { WCHAR *buf; DWORD n, cap; } Ver;
static BOOL version_line(const WCHAR *key, const WCHAR *value, void *ctx)
{
    Ver *v = ctx;
    int k = lstrlenW(key), l = lstrlenW(value);
    if (v->n + (DWORD)k + (DWORD)l + 3 > v->cap) return FALSE;
    memcpy(v->buf + v->n, key, k * sizeof(WCHAR));
    v->n += (DWORD)k;
    v->buf[v->n++] = '=';
    memcpy(v->buf + v->n, value, l * sizeof(WCHAR));
    v->n += (DWORD)l;
    v->buf[v->n++] = 0;
    return TRUE;
}

/* the data, UTF-16: the INF's path, then [Version]'s lines, each a string,
 * and an empty one; *@chars its length in characters */
static WCHAR *version_data(Inf *inf, DWORD *chars)
{
    Ver v = { alloc(32768 * sizeof(WCHAR)), 0, 32766 };
    if (!v.buf) return NULL;
    int k = lstrlenW(inf->path);
    memcpy(v.buf, inf->path, k * sizeof(WCHAR));
    v.n = (DWORD)k + 1;
    inf_lines(inf, L"Version", version_line, &v);
    v.buf[v.n++] = 0;
    *chars = v.n;
    return v.buf;
}

static BOOL get_info(const void *spec, BOOL ansi, DWORD search, void *out, DWORD size, PDWORD need)
{
    Inf *inf = NULL;
    BOOL mine = FALSE;
    if (search == INFINFO_INF_SPEC_IS_HINF) {
        inf = (Inf *)spec;
        if (!inf || inf == INVALID_HANDLE_VALUE || inf->magic != INF_MAGIC) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    } else {
        WCHAR name[MAX_PATH], path[MAX_PATH];
        if (!spec) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        if (ansi) MultiByteToWideChar(CP_ACP, 0, spec, -1, name, MAX_PATH);
        else lstrcpynW(name, spec, MAX_PATH);
        lstrcpyW(path, name);
        if (search != INFINFO_INF_NAME_IS_ABSOLUTE && GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
            UINT n = GetWindowsDirectoryW(path, MAX_PATH);
            if (!n || n > MAX_PATH - 20) lstrcpyW(path, L"C:\\Windows");
            lstrcatW(path, L"\\INF\\");
            lstrcatW(path, name);
        }
        inf = inf_open(path);
        if (!inf) { SetLastError(ERROR_FILE_NOT_FOUND_); return FALSE; }
        mine = TRUE;
    }
    DWORD chars = 0;
    WCHAR *data = version_data(inf, &chars);
    WCHAR sig[64];
    DWORD style = inf_get(inf, L"Version", L"Signature", sig, 64) ? INF_STYLE_WIN4 : INF_STYLE_OLDNT;
    if (mine) inf_close(inf);
    if (!data) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    DWORD bytes;
    char *adata = NULL;
    if (ansi) {
        int n = WideCharToMultiByte(CP_ACP, 0, data, (int)chars, NULL, 0, NULL, NULL);
        adata = alloc((SIZE_T)n + 1);
        if (adata) WideCharToMultiByte(CP_ACP, 0, data, (int)chars, adata, n, NULL, NULL);
        bytes = (DWORD)n;
    } else {
        bytes = chars * sizeof(WCHAR);
    }
    DWORD total = (DWORD)(sizeof(DWORD) * 2) + bytes;
    if (need) *need = total;
    BOOL ok = TRUE;
    if (out) {
        if (size < total) { SetLastError(ERROR_INSUFFICIENT_BUFFER); ok = FALSE; }
        else {
            SP_INF_INFORMATION_ *info = out;
            info->InfStyle = style;
            info->InfCount = 1;
            memcpy(info->VersionData, ansi ? (void *)adata : (void *)data, bytes);
        }
    } else if (!need) {
        SetLastError(ERROR_INVALID_PARAMETER);
        ok = FALSE;
    }
    release(adata);
    release(data);
    if (ok) SetLastError(0);
    return ok;
}

SETUPAPI BOOL WINAPI SetupGetInfInformationW(LPCVOID spec, DWORD search, PVOID out, DWORD size, PDWORD need)
{
    return get_info(spec, FALSE, search, out, size, need);
}
SETUPAPI BOOL WINAPI SetupGetInfInformationA(LPCVOID spec, DWORD search, PVOID out, DWORD size, PDWORD need)
{
    return get_info(spec, TRUE, search, out, size, need);
}

/* -----------------------------------------------------------------------
 * SetupInstallFromInfSection
 * ----------------------------------------------------------------------- */
typedef struct {
    Inf *inf;
    const WCHAR *section;                       /* the install section */
    const WCHAR *list;                          /* the CopyFiles/DelFiles/... section being read */
    WCHAR source[MAX_PATH];                     /* the source root, no trailing '\' */
    PSP_FILE_CALLBACK_ cb;
    PVOID ctx;
    BOOL ansi;
    HKEY relative;                              /* HKR */
    DWORD error;
} Install;

/* The folder a directory id names (dirids.h) */
static BOOL dirid_folder(int id, WCHAR *out)
{
    WCHAR win[MAX_PATH];
    UINT n = GetWindowsDirectoryW(win, MAX_PATH);
    if (!n || n > MAX_PATH - 40) lstrcpyW(win, L"C:\\Windows");
    switch (id) {
    case 10: lstrcpyW(out, win); return TRUE;                                   /* DIRID_WINDOWS */
    case 11: case 16425: GetSystemDirectoryW(out, MAX_PATH); return TRUE;       /* DIRID_SYSTEM, CSIDL_SYSTEM */
    case 12: GetSystemDirectoryW(out, MAX_PATH); lstrcatW(out, L"\\drivers"); return TRUE;
    case 17: lstrcpyW(out, win); lstrcatW(out, L"\\INF"); return TRUE;
    case 18: lstrcpyW(out, win); lstrcatW(out, L"\\Help"); return TRUE;
    case 20: lstrcpyW(out, win); lstrcatW(out, L"\\Fonts"); return TRUE;
    case 24: lstrcpynW(out, win, 3); out[2] = 0; lstrcatW(out, L"\\"); return TRUE;    /* DIRID_BOOT: the system drive */
    case 25: lstrcpyW(out, win); return TRUE;                                   /* DIRID_SHARED */
    case 53: lstrcpyW(out, L"C:\\Users\\Default"); return TRUE;
    case 16422: case 16426:                                                     /* Program Files (x86 too) */
        if (!GetEnvironmentVariableW(id == 16426 ? L"ProgramFiles(x86)" : L"ProgramFiles", out, MAX_PATH))
            lstrcpyW(out, L"C:\\Program Files");
        return TRUE;
    case 16427: case 16428:                                                     /* Common Files */
        if (!GetEnvironmentVariableW(L"CommonProgramFiles", out, MAX_PATH)) lstrcpyW(out, L"C:\\Program Files\\Common Files");
        return TRUE;
    }
    return FALSE;
}

/* @in with each %dirid% replaced */
static void expand(const WCHAR *in, WCHAR *out, int cap)
{
    int n = 0;
    for (const WCHAR *s = in; *s && n < cap - 1; s++) {
        if (*s == '%' && s[1] >= '0' && s[1] <= '9') {
            const WCHAR *e = s + 1;
            int id = 0;
            while (*e >= '0' && *e <= '9') id = id * 10 + (*e++ - '0');
            WCHAR dir[MAX_PATH];
            if (*e == '%' && dirid_folder(id, dir)) {
                for (WCHAR *d = dir; *d && n < cap - 1; d++) out[n++] = *d;
                s = e;
                continue;
            }
        }
        out[n++] = *s;
    }
    out[n] = 0;
}

/* The folder the files of list section @list go to */
static BOOL destination(Install *in, const WCHAR *list, WCHAR *out)
{
    WCHAR v[MAX_PATH], id[16], sub[MAX_PATH];
    if (!inf_get(in->inf, L"DestinationDirs", list, v, MAX_PATH) &&
        !inf_get(in->inf, L"DestinationDirs", L"DefaultDestDir", v, MAX_PATH))
        lstrcpyW(v, L"11");                                              /* (DIRID_DEFAULT) */
    inf_field(v, 0, id, 16);
    inf_field(v, 1, sub, MAX_PATH);
    if (!dirid_folder((int)number(id), out)) return FALSE;
    if (sub[0]) {
        WCHAR e[MAX_PATH];
        expand(sub, e, MAX_PATH);
        lstrcatW(out, L"\\");
        lstrcatW(out, e);
    }
    return TRUE;
}

/* Where source file @name is: the source root, the subfolder its disk's
 * SourceDisksNames path and its own SourceDisksFiles line name */
static void source_of(Install *in, const WCHAR *name, WCHAR *out)
{
    WCHAR line[MAX_PATH], disk[16] = L"", path[MAX_PATH] = L"", sub[MAX_PATH] = L"";
#ifdef _WIN64
    const WCHAR *files_arch = L"SourceDisksFiles.amd64", *names_arch = L"SourceDisksNames.amd64";
#else
    const WCHAR *files_arch = L"SourceDisksFiles.x86", *names_arch = L"SourceDisksNames.x86";
#endif
    if (inf_get(in->inf, files_arch, name, line, MAX_PATH) || inf_get(in->inf, L"SourceDisksFiles", name, line, MAX_PATH)) {
        inf_field(line, 0, disk, 16);
        inf_field(line, 1, sub, MAX_PATH);
        if (disk[0] && (inf_get(in->inf, names_arch, disk, line, MAX_PATH) || inf_get(in->inf, L"SourceDisksNames", disk, line, MAX_PATH)))
            inf_field(line, 3, path, MAX_PATH);
    }
    lstrcpyW(out, in->source);
    WCHAR *parts[2] = { path, sub };
    for (int i = 0; i < 2; i++) {
        WCHAR *p = parts[i];
        while (*p == '\\') p++;
        if (!*p) continue;
        lstrcatW(out, L"\\");
        lstrcatW(out, p);
    }
    lstrcatW(out, L"\\");
    lstrcatW(out, name);
}

/* Whether @path has a version resource */
static BOOL has_version(const WCHAR *path)
{
    HMODULE m = LoadLibraryExW(path, NULL, LOAD_LIBRARY_AS_DATAFILE);
    if (!m) return TRUE;                        /* (not a library: no reason to keep it) */
    BOOL yes = FindResourceW(m, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16)) != NULL;
    FreeLibrary(m);
    return yes;
}

/* A file NovaOS's own build put in the Windows folder (see the top) */
static BOOL protected_file(const WCHAR *path)
{
    WCHAR win[MAX_PATH];
    UINT n = GetWindowsDirectoryW(win, MAX_PATH);
    if (!n || n >= MAX_PATH) return FALSE;
    if (CompareStringW(LOCALE_INVARIANT, NORM_IGNORECASE, path, (int)n, win, (int)n) != CSTR_EQUAL) return FALSE;
    int k = lstrlenW(path);
    BOOL library = k > 4 && (!lstrcmpiW(path + k - 4, L".dll") || !lstrcmpiW(path + k - 4, L".exe") ||
                             !lstrcmpiW(path + k - 4, L".sys"));
    return library && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES && !has_version(path);
}

/* Tell the callback about a file operation; its answer */
static UINT notify_op(Install *in, UINT n, const WCHAR *target, const WCHAR *source, UINT err, UINT_PTR p2)
{
    if (!in->cb) return default_answer(n);
    char *t = in->ansi ? narrow(target) : NULL, *s = in->ansi ? narrow(source) : NULL;
    FILEPATHS_A_ a = { t, s, err, 0 };
    FILEPATHS_W_ w = { target, source, err, 0 };
    UINT r = in->cb(in->ctx, n, in->ansi ? (UINT_PTR)&a : (UINT_PTR)&w, p2);
    release(t);
    release(s);
    return r;
}

/* One line of a CopyFiles section: "dest[, source[, temp[, flags]]]" */
static BOOL copy_one(Install *in, const WCHAR *list, const WCHAR *line)
{
    WCHAR dst[MAX_PATH], src[MAX_PATH], flagv[32], dir[MAX_PATH], from[MAX_PATH], to[MAX_PATH];
    inf_field(line, 0, dst, MAX_PATH);
    inf_field(line, 1, src, MAX_PATH);
    inf_field(line, 3, flagv, 32);
    if (!dst[0]) return TRUE;
    if (!src[0]) lstrcpyW(src, dst);
    if (!destination(in, list, dir)) { in->error = ERROR_INVALID_DATA_; return FALSE; }
    source_of(in, src, from);
    lstrcpyW(to, dir);
    lstrcatW(to, L"\\");
    lstrcatW(to, dst);
    DWORD flags = number(flagv);
    BOOL exists = GetFileAttributesW(to) != INVALID_FILE_ATTRIBUTES;
    if (exists && (flags & 0x0010)) return TRUE;                   /* COPYFLG_NO_OVERWRITE */
    if (exists && protected_file(to)) {
        log_line(L"keeps NovaOS's own", to, NULL);
        return TRUE;
    }
    UINT op = notify_op(in, SPFILENOTIFY_STARTCOPY, to, from, 0, FILEOP_COPY);
    if (op == FILEOP_SKIP) return TRUE;
    if (op != FILEOP_DOIT) { in->error = ERROR_CANCELLED; return FALSE; }
    CreateDirectoryW(dir, NULL);
    make_parents(to);
    for (;;) {
        if (exists) SetFileAttributesW(to, FILE_ATTRIBUTE_NORMAL);
        if (CopyFileW(from, to, FALSE)) break;
        UINT err = GetLastError();
        op = notify_op(in, SPFILENOTIFY_COPYERROR, to, from, err, 0);
        if (op == FILEOP_SKIP) { log_line(L"skipped", from, to); notify_op(in, SPFILENOTIFY_ENDCOPY, to, from, err, 0); return TRUE; }
        if (op != FILEOP_DOIT) { log_line(L"could not copy", from, to); in->error = err; return FALSE; }
    }
    log_line(L"copied", from, to);
    notify_op(in, SPFILENOTIFY_ENDCOPY, to, from, 0, 0);
    return TRUE;
}

static BOOL copy_line(const WCHAR *key, const WCHAR *value, void *ctx)
{
    Install *in = ctx;
    WCHAR line[MAX_PATH * 2];
    lstrcpynW(line, key, MAX_PATH);                                /* (a line with no '=' comes whole as its value) */
    if (key[0]) { lstrcatW(line, L"="); lstrcatW(line, value); }
    else lstrcpynW(line, value, MAX_PATH * 2);
    return copy_one(in, in->list, line);
}

static BOOL delete_line(const WCHAR *key, const WCHAR *value, void *ctx)
{
    Install *in = ctx;
    WCHAR name[MAX_PATH], dir[MAX_PATH], path[MAX_PATH];
    inf_field(key[0] ? key : value, 0, name, MAX_PATH);
    if (!name[0] || !destination(in, in->list, dir)) return TRUE;
    lstrcpyW(path, dir);
    lstrcatW(path, L"\\");
    lstrcatW(path, name);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES || protected_file(path)) return TRUE;
    if (notify_op(in, SPFILENOTIFY_STARTDELETE, path, NULL, 0, FILEOP_DELETE) != FILEOP_DOIT) return TRUE;
    SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(path);
    notify_op(in, SPFILENOTIFY_ENDDELETE, path, NULL, 0, 0);
    return TRUE;
}

static BOOL rename_line(const WCHAR *key, const WCHAR *value, void *ctx)
{
    Install *in = ctx;
    WCHAR line[MAX_PATH * 2], to_name[MAX_PATH], from_name[MAX_PATH], dir[MAX_PATH], from[MAX_PATH], to[MAX_PATH];
    lstrcpynW(line, key, MAX_PATH);
    if (key[0]) { lstrcatW(line, L"="); lstrcatW(line, value); }
    else lstrcpynW(line, value, MAX_PATH * 2);
    inf_field(line, 0, to_name, MAX_PATH);
    inf_field(line, 1, from_name, MAX_PATH);
    if (!to_name[0] || !from_name[0] || !destination(in, in->list, dir)) return TRUE;
    lstrcpyW(from, dir); lstrcatW(from, L"\\"); lstrcatW(from, from_name);
    lstrcpyW(to, dir); lstrcatW(to, L"\\"); lstrcatW(to, to_name);
    if (protected_file(from) || protected_file(to)) return TRUE;
    if (notify_op(in, SPFILENOTIFY_STARTRENAME, to, from, 0, FILEOP_RENAME) != FILEOP_DOIT) return TRUE;
    MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING);
    notify_op(in, SPFILENOTIFY_ENDRENAME, to, from, 0, 0);
    return TRUE;
}

/* "HKxx, subkey, value, flags, data[, data...]" */
static HKEY root_key(Install *in, const WCHAR *root)
{
    if (!lstrcmpiW(root, L"HKLM") || !lstrcmpiW(root, L"HKEY_LOCAL_MACHINE")) return HKEY_LOCAL_MACHINE;
    if (!lstrcmpiW(root, L"HKCU") || !lstrcmpiW(root, L"HKEY_CURRENT_USER")) return HKEY_CURRENT_USER;
    if (!lstrcmpiW(root, L"HKCR") || !lstrcmpiW(root, L"HKEY_CLASSES_ROOT")) return HKEY_CLASSES_ROOT;
    if (!lstrcmpiW(root, L"HKU") || !lstrcmpiW(root, L"HKEY_USERS")) return HKEY_USERS;
    if (!lstrcmpiW(root, L"HKR")) return in->relative;
    return NULL;
}

static void joined(const WCHAR *key, const WCHAR *value, WCHAR *line, int cap)
{
    lstrcpynW(line, key, cap);
    if (key[0]) { lstrcatW(line, L"="); }
    int k = lstrlenW(line);
    lstrcpynW(line + k, value, cap - k);
}

static BOOL addreg_line(const WCHAR *key, const WCHAR *value, void *ctx)
{
    Install *in = ctx;
    WCHAR line[1024], root[64], sub[512], name[256], fl[32], data[512];
    /* (an AddReg line has no '=' of its own: a "key" here is part of it) */
    lstrcpynW(line, key, 1024);
    if (key[0]) lstrcatW(line, L"=");
    lstrcatW(line, value);
    if (!key[0]) lstrcpynW(line, value, 1024);
    inf_field(line, 0, root, 64);
    inf_field(line, 1, sub, 512);
    inf_field(line, 2, name, 256);
    inf_field(line, 3, fl, 32);
    inf_field(line, 4, data, 512);
    HKEY base = root_key(in, root), k;
    if (!base) return TRUE;
    WCHAR esub[512], edata[512];
    expand(sub, esub, 512);
    expand(data, edata, 512);
    if (RegCreateKeyExW(base, esub, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL)) return TRUE;
    DWORD flags = number(fl);
    const WCHAR *vn = name[0] ? name : NULL;
    if (flags & 0x2) {                                             /* FLG_ADDREG_NOCLOBBER */
        if (!RegQueryValueExW(k, vn, NULL, NULL, NULL, NULL)) { RegCloseKey(k); return TRUE; }
    }
    if (flags & 0x10) {                                            /* FLG_ADDREG_KEYONLY */
    } else if ((flags & 0xFFFF0001) == 0x00010001) {               /* FLG_ADDREG_TYPE_DWORD */
        DWORD d = number(edata);
        RegSetValueExW(k, vn, 0, REG_DWORD, (const BYTE *)&d, sizeof(d));
    } else if ((flags & 0xFFFF0001) == 0x00010000) {               /* FLG_ADDREG_TYPE_MULTI_SZ */
        int n = lstrlenW(edata);
        edata[n + 1] = 0;
        RegSetValueExW(k, vn, 0, REG_MULTI_SZ, (const BYTE *)edata, (DWORD)((n + 2) * sizeof(WCHAR)));
    } else if ((flags & 0xFFFF0001) == 0x00020000) {               /* FLG_ADDREG_TYPE_EXPAND_SZ */
        RegSetValueExW(k, vn, 0, REG_EXPAND_SZ, (const BYTE *)edata, (DWORD)((lstrlenW(edata) + 1) * sizeof(WCHAR)));
    } else if (flags & 0x1) {                                      /* FLG_ADDREG_BINVALUETYPE: hex bytes */
        BYTE bytes[256];
        DWORD nb = 0;
        for (int f = 4; nb < sizeof(bytes); f++) {
            WCHAR b[16];
            inf_field(line, f, b, 16);
            if (!b[0]) break;
            WCHAR hex[20] = L"0x";
            lstrcatW(hex, b);
            bytes[nb++] = (BYTE)number(hex);
        }
        DWORD type = flags >> 16 ? flags >> 16 : REG_BINARY;
        RegSetValueExW(k, vn, 0, type, bytes, nb);
    } else {
        RegSetValueExW(k, vn, 0, REG_SZ, (const BYTE *)edata, (DWORD)((lstrlenW(edata) + 1) * sizeof(WCHAR)));
    }
    RegCloseKey(k);
    return TRUE;
}

static BOOL delreg_line(const WCHAR *key, const WCHAR *value, void *ctx)
{
    Install *in = ctx;
    WCHAR line[1024], root[64], sub[512], name[256];
    joined(key, value, line, 1024);
    inf_field(line, 0, root, 64);
    inf_field(line, 1, sub, 512);
    inf_field(line, 2, name, 256);
    HKEY base = root_key(in, root);
    if (!base || !sub[0]) return TRUE;
    if (name[0]) {
        HKEY k;
        if (!RegOpenKeyExW(base, sub, 0, KEY_SET_VALUE, &k)) { RegDeleteValueW(k, name); RegCloseKey(k); }
    } else {
        RegDeleteTreeW(base, sub);
        RegDeleteKeyW(base, sub);
    }
    return TRUE;
}

/* "dirid, subdir, file, flags[, ...]": call the library's DllRegisterServer */
typedef HRESULT (WINAPI *register_fn)(void);
static BOOL regdll_line(const WCHAR *key, const WCHAR *value, void *ctx)
{
    Install *in = ctx;
    WCHAR line[1024], id[16], sub[MAX_PATH], file[MAX_PATH], path[MAX_PATH];
    joined(key, value, line, 1024);
    inf_field(line, 0, id, 16);
    inf_field(line, 1, sub, MAX_PATH);
    inf_field(line, 2, file, MAX_PATH);
    if (!file[0] || !dirid_folder((int)number(id), path)) return TRUE;
    if (sub[0]) { lstrcatW(path, L"\\"); lstrcatW(path, sub); }
    lstrcatW(path, L"\\");
    lstrcatW(path, file);
    HMODULE m = LoadLibraryW(path);
    if (m) {
        register_fn fn = (register_fn)(void (*)(void))GetProcAddress(m, in->list == NULL ? "DllUnregisterServer" : "DllRegisterServer");
        if (fn) fn();
        FreeLibrary(m);
        log_line(L"registered", path, NULL);
    }
    return TRUE;
}

/* Each section named in the comma-separated @names, read by @fn; a name
 * starting '@' (CopyFiles/DelFiles only) is a single file */
static void each_list(Install *in, const WCHAR *names, inf_line_fn fn, BOOL files)
{
    for (int i = 0;; i++) {
        WCHAR name[256];
        inf_field(names, i, name, 256);
        if (!name[0]) {
            WCHAR probe[256];
            inf_field(names, i + 1, probe, 256);
            if (!probe[0]) break;
            continue;
        }
        if (files && name[0] == '@') {
            in->list = in->section;
            fn(L"", name + 1, in);
            continue;
        }
        in->list = name;
        inf_lines(in->inf, name, fn, in);
    }
}

typedef struct { Install *in; DWORD flags; } Run;
static BOOL directive(const WCHAR *key, const WCHAR *value, void *ctx)
{
    Run *r = ctx;
    Install *in = r->in;
    if (in->error) return FALSE;
    if (r->flags & SPINST_FILES) {
        if (!lstrcmpiW(key, L"CopyFiles")) each_list(in, value, copy_line, TRUE);
        else if (!lstrcmpiW(key, L"DelFiles")) each_list(in, value, delete_line, TRUE);
        else if (!lstrcmpiW(key, L"RenFiles")) each_list(in, value, rename_line, FALSE);
    }
    return !in->error;
}
static BOOL reg_directive(const WCHAR *key, const WCHAR *value, void *ctx)
{
    Run *r = ctx;
    Install *in = r->in;
    if (r->flags & SPINST_REGISTRY) {
        if (!lstrcmpiW(key, L"DelReg")) each_list(in, value, delreg_line, FALSE);
        else if (!lstrcmpiW(key, L"AddReg")) each_list(in, value, addreg_line, FALSE);
    }
    if ((r->flags & SPINST_REGSVR) && !lstrcmpiW(key, L"RegisterDlls")) each_list(in, value, regdll_line, FALSE);
    if ((r->flags & SPINST_UNREGSVR) && !lstrcmpiW(key, L"UnregisterDlls")) {
        for (int i = 0;; i++) {
            WCHAR name[256];
            inf_field(value, i, name, 256);
            if (!name[0]) break;
            in->list = NULL;                    /* (regdll_line: unregister) */
            inf_lines(in->inf, name, regdll_line, in);
        }
    }
    return TRUE;
}

static BOOL any(const WCHAR *k, const WCHAR *v, void *ctx) { (void)k; (void)v; *(BOOL *)ctx = TRUE; return FALSE; }

static BOOL install(HWND owner, HANDLE h, const WCHAR *section, UINT flags, HKEY relative, const WCHAR *source,
                    PSP_FILE_CALLBACK_ cb, PVOID ctx, BOOL ansi)
{
    (void)owner;
    Inf *inf = h;
    if (!inf || inf == INVALID_HANDLE_VALUE || inf->magic != INF_MAGIC || !section) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    BOOL present = FALSE;
    inf_lines(inf, section, any, &present);
    if (!present) {
        /* (an empty section is still a section; only a missing one fails) */
        WCHAR probe[2];
        const WCHAR *p = inf->text;
        BOOL found = FALSE;
        int sl = lstrlenW(section);
        for (; *p && !found; p++)
            if (*p == '[' && CompareStringW(LOCALE_INVARIANT, NORM_IGNORECASE, p + 1, sl, section, sl) == CSTR_EQUAL && p[1 + sl] == ']')
                found = TRUE;
        (void)probe;
        if (!found) { SetLastError(ERROR_SECTION_NOT_FOUND_); return FALSE; }
    }
    Install *in = alloc(sizeof(Install));
    if (!in) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    in->inf = inf;
    in->section = section;
    in->cb = cb;
    in->ctx = ctx;
    in->ansi = ansi;
    in->relative = relative;
    if (source && source[0]) lstrcpynW(in->source, source, MAX_PATH);
    else {
        lstrcpyW(in->source, inf->path);
        WCHAR *cut = in->source;
        for (WCHAR *s = in->source; *s; s++) if (*s == '\\') cut = s;
        *cut = 0;
    }
    int k = lstrlenW(in->source);
    while (k > 3 && in->source[k - 1] == '\\') in->source[--k] = 0;
    log_line(L"installs", section, inf->path);
    Run r = { in, flags };
    if (flags & SPINST_FILES) {
        if (cb) cb(ctx, SPFILENOTIFY_STARTQUEUE, 0, 0);
        inf_lines(inf, section, directive, &r);
        if (cb) cb(ctx, SPFILENOTIFY_ENDQUEUE, !in->error, 0);
    }
    if (!in->error) inf_lines(inf, section, reg_directive, &r);
    DWORD err = in->error;
    release(in);
    SetLastError(err);
    return !err;
}

SETUPAPI BOOL WINAPI SetupInstallFromInfSectionW(HWND owner, HANDLE inf, LPCWSTR section, UINT flags, HKEY relative,
                                                 LPCWSTR source, UINT copy_flags, PSP_FILE_CALLBACK_ cb, PVOID ctx,
                                                 PVOID devs, PVOID dev)
{
    (void)copy_flags; (void)devs; (void)dev;
    return install(owner, inf, section, flags, relative, source, cb, ctx, FALSE);
}

SETUPAPI BOOL WINAPI SetupInstallFromInfSectionA(HWND owner, HANDLE inf, LPCSTR section, UINT flags, HKEY relative,
                                                 LPCSTR source, UINT copy_flags, PSP_FILE_CALLBACK_ cb, PVOID ctx,
                                                 PVOID devs, PVOID dev)
{
    (void)copy_flags; (void)devs; (void)dev;
    WCHAR *s = wide(section), *src = wide(source);
    BOOL ok = install(owner, inf, s, flags, relative, src, cb, ctx, TRUE);
    DWORD e = GetLastError();
    release(s);
    release(src);
    SetLastError(e);
    return ok;
}

/* -----------------------------------------------------------------------
 * OS components: an exception package's record (its component GUID, its
 * name and version), kept under the setup key
 * ----------------------------------------------------------------------- */
#define COMPONENTS_KEY L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Setup\\OC Manager\\Components"

#pragma pack(push, 8)
typedef struct {
    DWORD SizeOfStruct;
    GUID ComponentGuid;
    WCHAR Name[64];
    WCHAR Description[128];
    WORD VersionMajor, VersionMinor;
    WORD BuildNumber, QFENumber;
    WCHAR InfName[64];
} COMPONENT_W_;
#pragma pack(pop)

static void hex(WCHAR *out, DWORD v, int digits)
{
    for (int i = digits - 1; i >= 0; i--, v >>= 4) out[i] = L"0123456789ABCDEF"[v & 15];
}

/* "{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}" */
static void guid_name(const GUID *g, WCHAR *out)
{
    out[0] = '{';
    hex(out + 1, g->Data1, 8);
    out[9] = '-';
    hex(out + 10, g->Data2, 4);
    out[14] = '-';
    hex(out + 15, g->Data3, 4);
    out[19] = '-';
    hex(out + 20, g->Data4[0], 2);
    hex(out + 22, g->Data4[1], 2);
    out[24] = '-';
    for (int i = 0; i < 6; i++) hex(out + 25 + 2 * i, g->Data4[2 + i], 2);
    out[37] = '}';
    out[38] = 0;
}

static void component_key(const GUID *g, WCHAR *path, WCHAR *name)
{
    guid_name(g, name);
    lstrcpyW(path, COMPONENTS_KEY L"\\");
    lstrcatW(path, name);
}

SETUPAPI BOOL WINAPI SetupRegisterOsComponent(void *component, void *source, void *backup)
{
    (void)source; (void)backup;
    COMPONENT_W_ *c = component;
    if (!c) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    WCHAR path[256], g[64];
    component_key(&c->ComponentGuid, path, g);
    HKEY k;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL)) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    DWORD n = c->SizeOfStruct && c->SizeOfStruct < sizeof(COMPONENT_W_) ? c->SizeOfStruct : (DWORD)sizeof(COMPONENT_W_);
    RegSetValueExW(k, L"Component", 0, REG_BINARY, (const BYTE *)c, n);
    RegCloseKey(k);
    log_line(L"registered component", g, NULL);
    SetLastError(0);
    return TRUE;
}

SETUPAPI BOOL WINAPI SetupUnRegisterOsComponent(const GUID *guid)
{
    if (!guid) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    WCHAR path[256], g[64];
    component_key(guid, path, g);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, path);
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, path);
    SetLastError(0);
    return TRUE;
}

SETUPAPI BOOL WINAPI SetupQueryRegisteredOsComponent(const GUID *guid, void *component, void *source)
{
    (void)source;
    if (!guid || !component) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    WCHAR path[256], g[64];
    component_key(guid, path, g);
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &k)) { SetLastError(ERROR_FILE_NOT_FOUND_); return FALSE; }
    COMPONENT_W_ *c = component;
    DWORD want = c->SizeOfStruct && c->SizeOfStruct <= sizeof(COMPONENT_W_) ? c->SizeOfStruct : (DWORD)sizeof(COMPONENT_W_);
    DWORD n = want;
    LONG e = RegQueryValueExW(k, L"Component", NULL, NULL, (BYTE *)c, &n);
    RegCloseKey(k);
    c->SizeOfStruct = want;
    if (e) { SetLastError(ERROR_FILE_NOT_FOUND_); return FALSE; }
    SetLastError(0);
    return TRUE;
}
