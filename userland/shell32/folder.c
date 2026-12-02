/*
 * folder.c — the shell namespace's folders (IShellFolder) over the file
 * system: SHGetDesktopFolder's desktop, whose children are the drives, and
 * a folder for each directory, bound from an item ID list.
 *
 * An item here is one SHITEMID holding a full path (UTF-16), as everywhere
 * in NovaOS's shell32, so a child's relative ID list is also absolute and
 * a parent's list followed by a child's names the child (its last item).
 * Display names are the file names (a drive: "Local Disk (C:)"), or the
 * full path for SHGDN_FORPARSING.  Views, context menus and renaming are
 * not offered (E_NOTIMPL), as for a folder without them.
 */
#define NOVA_BUILD_SHELL32
#include <windows.h>
#include <shobjidl.h>
#include "recycle_namespace.h"

#define E_NOTIMPL_     ((HRESULT)0x80004001L)
#define E_NOINTERFACE_ ((HRESULT)0x80004002L)
#define E_POINTER_     ((HRESULT)0x80004003L)
#define E_INVALIDARG_  ((HRESULT)0x80070057L)
#define E_OUTOFMEMORY_ ((HRESULT)0x8007000EL)
#define HR_WIN32(e)    ((HRESULT)(0x80070000L | (e)))

/* IShellFolder flags (shobjidl.h) */
#define SHCONTF_FOLDERS          0x20
#define SHCONTF_NONFOLDERS       0x40
#define SHCONTF_INCLUDEHIDDEN    0x80
#define SHGDN_INFOLDER           0x1
#define SHGDN_FORPARSING         0x8000
#define SFGAO_CANCOPY            0x1
#define SFGAO_CANMOVE            0x2
#define SFGAO_CANRENAME          0x10
#define SFGAO_CANDELETE          0x20
#define SFGAO_READONLY           0x40000
#define SFGAO_HIDDEN             0x80000
#define SFGAO_STREAM             0x400000
#define SFGAO_STORAGEANCESTOR    0x800000
#define SFGAO_FILESYSANCESTOR    0x10000000
#define SFGAO_FOLDER             0x20000000
#define SFGAO_FILESYSTEM         0x40000000
#define SFGAO_HASSUBFOLDER       0x80000000u
#define STRRET_WSTR              0

typedef struct { WORD cb; BYTE abID[1]; } ItemId;
typedef struct { UINT uType; union { LPWSTR pOleStr; UINT uOffset; char cStr[MAX_PATH]; }; } StrRet;

LPVOID sh_pidl_from_path(const WCHAR *path);            /* shell32.c */
HRESULT shell_context_menu_create(UINT count, LPCWSTR const *paths,
                                   REFIID iid, void **out); /* contextmenu.c */
HRESULT shell_context_background_create(LPCWSTR folder, REFIID iid, void **out);

static const GUID IID_IUnknown_ = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IShellFolder_ = { 0x000214E6, 0x0000, 0x0000, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IEnumIDList_ = { 0x000214F2, 0x0000, 0x0000, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

static int glen(const WCHAR *s) { int n = 0; while (s[n]) n++; return n; }
static void wput(WCHAR *d, const WCHAR *s, int n) { for (int i = 0; i < n; i++) d[i] = s[i]; }   /* (shell32 has no C runtime) */
static BOOL same_guid(REFIID a, const GUID *b)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    for (int i = 0; i < (int)sizeof(GUID); i++) if (x[i] != y[i]) return FALSE;
    return TRUE;
}

/* The path an ID list names (its last item; "" for the desktop) */
static void pidl_path(const void *pidl, WCHAR *out)
{
    out[0] = 0;
    const BYTE *p = pidl, *last = NULL;
    for (; p && *(const WORD *)p; p += *(const WORD *)p) last = p;
    if (!last) return;
    const WCHAR *s = (const WCHAR *)(last + 2);
    int n = 0, cap = (*(const WORD *)last - 2) / 2;
    while (n < cap && n < MAX_PATH - 1 && s[n]) { out[n] = s[n]; n++; }
    out[n] = 0;
}

/* ---- the item enumerator ----------------------------------------------- */
typedef struct EnumIds { const struct EnumVtbl *v; LONG refs; void **items; ULONG n, at; } EnumIds;
struct EnumVtbl {
    HRESULT (WINAPI *qi)(EnumIds *, REFIID, void **);
    ULONG (WINAPI *add)(EnumIds *);
    ULONG (WINAPI *rel)(EnumIds *);
    HRESULT (WINAPI *next)(EnumIds *, ULONG, void **, ULONG *);
    HRESULT (WINAPI *skip)(EnumIds *, ULONG);
    HRESULT (WINAPI *reset)(EnumIds *);
    HRESULT (WINAPI *clone)(EnumIds *, EnumIds **);
};
static const struct EnumVtbl g_enum_vtbl;

static HRESULT WINAPI en_qi(EnumIds *e, REFIID iid, void **out)
{
    if (!out) return E_POINTER_;
    if (same_guid(iid, &IID_IUnknown_) || same_guid(iid, &IID_IEnumIDList_)) { *out = e; e->v->add(e); return S_OK; }
    *out = NULL;
    return E_NOINTERFACE_;
}
static ULONG WINAPI en_add(EnumIds *e) { return (ULONG)InterlockedIncrement(&e->refs); }
static ULONG WINAPI en_rel(EnumIds *e)
{
    LONG r = InterlockedDecrement(&e->refs);
    if (!r) {
        for (ULONG i = 0; i < e->n; i++) LocalFree(e->items[i]);
        HeapFree(GetProcessHeap(), 0, e->items);
        HeapFree(GetProcessHeap(), 0, e);
    }
    return (ULONG)r;
}
static HRESULT WINAPI en_next(EnumIds *e, ULONG want, void **out, ULONG *got)
{
    if ((want && !out) || (want > 1 && !got)) return E_POINTER_;
    ULONG k = 0;
    BOOL allocation_failed = FALSE;
    while (k < want && e->at < e->n) {
        const BYTE *source = e->items[e->at];
        SIZE_T size = 0;
        const BYTE *cursor = source;
        while (*(const WORD *)cursor) { size += *(const WORD *)cursor; cursor += *(const WORD *)cursor; }
        size += sizeof(WORD);
        out[k] = LocalAlloc(LMEM_FIXED, size);
        if (!out[k]) { allocation_failed = TRUE; break; }
        CopyMemory(out[k], source, size);
        k++; e->at++;
    }
    if (got) *got = k;
    return allocation_failed ? E_OUTOFMEMORY_ : k == want ? S_OK : S_FALSE;
}
static HRESULT WINAPI en_skip(EnumIds *e, ULONG n)
{
    if (n > e->n - e->at) {
        e->at = e->n;
        return S_FALSE;
    }
    e->at += n;
    return S_OK;
}
static HRESULT WINAPI en_reset(EnumIds *e) { e->at = 0; return S_OK; }
static BOOL en_push_pidl(EnumIds *e, const void *pidl, ULONG *cap);
static HRESULT WINAPI en_clone(EnumIds *e, EnumIds **out)
{
    if (!out) return E_POINTER_;
    *out = NULL;
    EnumIds *copy = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*copy));
    if (!copy) return E_OUTOFMEMORY_;
    copy->v = &g_enum_vtbl;
    copy->refs = 1;
    copy->at = e->at;
    ULONG cap = 0;
    for (ULONG i = 0; i < e->n; i++) {
        if (!en_push_pidl(copy, e->items[i], &cap)) {
            en_rel(copy);
            return E_OUTOFMEMORY_;
        }
    }
    *out = copy;
    return S_OK;
}
static const struct EnumVtbl g_enum_vtbl = { en_qi, en_add, en_rel, en_next, en_skip, en_reset, en_clone };

static BOOL en_push_pidl(EnumIds *e, const void *pidl, ULONG *cap)
{
    if (!pidl) return FALSE;
    if (e->n == *cap) {
        ULONG nc = *cap ? *cap * 2 : 16;
        void **p = e->items ? HeapReAlloc(GetProcessHeap(), 0, e->items, nc * sizeof(*p)) : HeapAlloc(GetProcessHeap(), 0, nc * sizeof(*p));
        if (!p) return FALSE;
        e->items = p;
        *cap = nc;
    }
    const BYTE *source = pidl;
    SIZE_T size = 0;
    const BYTE *cursor = source;
    while (*(const WORD *)cursor) { size += *(const WORD *)cursor; cursor += *(const WORD *)cursor; }
    size += sizeof(WORD);
    void *copy = LocalAlloc(LMEM_FIXED, size);
    if (!copy) return FALSE;
    CopyMemory(copy, pidl, size);
    e->items[e->n++] = copy;
    return TRUE;
}

static BOOL en_push_path(EnumIds *e, const WCHAR *path, ULONG *cap)
{
    void *pidl = sh_pidl_from_path(path);
    if (!pidl) return FALSE;
    BOOL ok = en_push_pidl(e, pidl, cap);
    LocalFree(pidl);
    return ok;
}

/* ---- folders ----------------------------------------------------------- */
typedef struct Folder { const struct FolderVtbl *v; LONG refs; DWORD kind; WCHAR path[MAX_PATH]; } Folder;   /* path "": the desktop */
#define FOLDER_FILESYSTEM 0u
#define FOLDER_RECYCLE_BIN 1u
struct FolderVtbl {
    HRESULT (WINAPI *qi)(Folder *, REFIID, void **);
    ULONG (WINAPI *add)(Folder *);
    ULONG (WINAPI *rel)(Folder *);
    HRESULT (WINAPI *parse)(Folder *, HWND, void *, LPWSTR, ULONG *, void **, ULONG *);
    HRESULT (WINAPI *enumobj)(Folder *, HWND, DWORD, EnumIds **);
    HRESULT (WINAPI *bind)(Folder *, const void *, void *, REFIID, void **);
    HRESULT (WINAPI *bindstg)(Folder *, const void *, void *, REFIID, void **);
    HRESULT (WINAPI *compare)(Folder *, LPARAM, const void *, const void *);
    HRESULT (WINAPI *view)(Folder *, HWND, REFIID, void **);
    HRESULT (WINAPI *attrs)(Folder *, UINT, const void **, ULONG *);
    HRESULT (WINAPI *uiobj)(Folder *, HWND, UINT, const void **, REFIID, UINT *, void **);
    HRESULT (WINAPI *name)(Folder *, const void *, DWORD, StrRet *);
    HRESULT (WINAPI *setname)(Folder *, HWND, const void *, LPCWSTR, DWORD, void **);
};
static const struct FolderVtbl g_folder_vtbl;

static Folder *folder_new(const WCHAR *path)
{
    Folder *f = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*f));
    if (!f) return NULL;
    f->v = &g_folder_vtbl;
    f->refs = 1;
    f->kind = FOLDER_FILESYSTEM;
    int n = glen(path);
    if (n >= MAX_PATH) n = MAX_PATH - 1;
    wput(f->path, path, n);
    f->path[n] = 0;
    return f;
}

static Folder *recycle_folder_new(void)
{
    Folder *f = folder_new(L"");
    if (f) f->kind = FOLDER_RECYCLE_BIN;
    return f;
}

static HRESULT WINAPI f_qi(Folder *f, REFIID iid, void **out)
{
    if (!out) return E_POINTER_;
    if (same_guid(iid, &IID_IUnknown_) || same_guid(iid, &IID_IShellFolder_)) { *out = f; f->v->add(f); return S_OK; }
    *out = NULL;
    return E_NOINTERFACE_;
}
static ULONG WINAPI f_add(Folder *f) { return (ULONG)InterlockedIncrement(&f->refs); }
static ULONG WINAPI f_rel(Folder *f)
{
    LONG r = InterlockedDecrement(&f->refs);
    if (!r) HeapFree(GetProcessHeap(), 0, f);
    return (ULONG)r;
}

/* What a file or folder is, as SFGAO_* flags (0: it does not exist) */
static ULONG item_attrs(const WCHAR *path)
{
    DWORD a = GetFileAttributesW(path);
    if (a == INVALID_FILE_ATTRIBUTES) return 0;
    ULONG r = SFGAO_FILESYSTEM | SFGAO_CANCOPY | SFGAO_CANMOVE | SFGAO_CANRENAME | SFGAO_CANDELETE;
    if (a & FILE_ATTRIBUTE_DIRECTORY) r |= SFGAO_FOLDER | SFGAO_HASSUBFOLDER | SFGAO_FILESYSANCESTOR | SFGAO_STORAGEANCESTOR;
    else r |= SFGAO_STREAM;
    if (a & FILE_ATTRIBUTE_READONLY) r |= SFGAO_READONLY;
    if (a & FILE_ATTRIBUTE_HIDDEN) r |= SFGAO_HIDDEN;
    return r;
}

static HRESULT recycle_query_id(LPCWSTR entry_id, WCHAR display[MAX_PATH],
                                WCHAR original[MAX_PATH],
                                ULONGLONG *bytes, DWORD *attributes)
{
    return Shell32RecycleLookup(entry_id, display, original, bytes, attributes);
}

static ULONG recycle_item_attrs(LPCWSTR entry_id)
{
    WCHAR name[MAX_PATH], original[MAX_PATH];
    ULONGLONG bytes;
    DWORD attributes;
    if (FAILED(recycle_query_id(entry_id, name, original, &bytes, &attributes))) return 0;
    return SFGAO_CANCOPY | SFGAO_CANMOVE;
}

static ULONG pidl_attrs_for_folder(Folder *folder, const void *pidl)
{
    BOOL is_root = FALSE;
    WCHAR entry_id[SHELL32_RECYCLE_ID_CAP];
    if (Shell32RecycleDecodePidl(pidl, TRUE, &is_root, entry_id)) {
        if (is_root) return SFGAO_FOLDER | SFGAO_HASSUBFOLDER;
        return recycle_item_attrs(entry_id);
    }
    if (Shell32RecycleIsPidl(pidl)) return 0;
    WCHAR path[MAX_PATH];
    pidl_path(pidl, path);
    (void)folder;
    return item_attrs(path);
}

/* A name inside this folder (or a full path) as an ID list */
static HRESULT WINAPI f_parse(Folder *f, HWND w, void *bc, LPWSTR name, ULONG *eaten, void **out, ULONG *attrs)
{
    (void)w; (void)bc;
    if (!out) return E_POINTER_;
    *out = NULL;
    if (!name) return E_INVALIDARG_;
    if (f->kind == FOLDER_RECYCLE_BIN) {
        WCHAR display[MAX_PATH], original[MAX_PATH];
        if (FAILED(recycle_query_id(name, display, original, NULL, NULL)))
            return HR_WIN32(ERROR_FILE_NOT_FOUND);
        *out = Shell32RecycleEntryPidl(name);
        if (!*out) return E_OUTOFMEMORY_;
        if (eaten) *eaten = (ULONG)glen(name);
        if (attrs) *attrs &= recycle_item_attrs(name);
        return S_OK;
    }
    WCHAR rel[MAX_PATH], full[MAX_PATH];
    int n = glen(name), k = 0;
    BOOL absolute = n >= 2 && (name[1] == ':' || (name[0] == '\\' && name[1] == '\\'));
    if (!absolute && f->path[0]) {
        int pl = glen(f->path);
        if (pl + 1 + n >= MAX_PATH) return E_INVALIDARG_;
        wput(rel, f->path, pl);
        k = pl;
        if (rel[k - 1] != '\\') rel[k++] = '\\';
    }
    if (k + n >= MAX_PATH) return E_INVALIDARG_;
    wput(rel + k, name, n + 1);
    if (!GetFullPathNameW(rel, MAX_PATH, full, NULL)) return HR_WIN32(GetLastError());
    ULONG a = item_attrs(full);
    if (!a) return HR_WIN32(ERROR_FILE_NOT_FOUND);
    if (!(*out = sh_pidl_from_path(full))) return E_OUTOFMEMORY_;
    if (eaten) *eaten = (ULONG)n;
    if (attrs) *attrs &= a;
    return S_OK;
}

static HRESULT WINAPI f_enum(Folder *f, HWND w, DWORD flags, EnumIds **out)
{
    (void)w;
    if (!out) return E_POINTER_;
    *out = NULL;
    EnumIds *e = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*e));
    if (!e) return E_OUTOFMEMORY_;
    e->v = &g_enum_vtbl;
    e->refs = 1;
    ULONG cap = 0;
    if (f->kind == FOLDER_RECYCLE_BIN) {
        if (flags & SHCONTF_NONFOLDERS) {
            for (UINT index = 0; index < 65536; ++index) {
                WCHAR id[SHELL32_RECYCLE_ID_CAP], display[MAX_PATH], original[MAX_PATH];
                ULONGLONG bytes = 0;
                DWORD attributes = 0;
                HRESULT hr = Shell32RecycleQuery(NULL, TRUE, index, id, display, original,
                                                 &bytes, &attributes);
                if (hr == HR_WIN32(ERROR_NO_MORE_FILES)) break;
                if (FAILED(hr)) { en_rel(e); return hr; }
                void *pidl = Shell32RecycleEntryPidl(id);
                if (!pidl || !en_push_pidl(e, pidl, &cap)) {
                    if (pidl) LocalFree(pidl);
                    en_rel(e);
                    return E_OUTOFMEMORY_;
                }
                LocalFree(pidl);
            }
        }
    } else if (!f->path[0]) {                            /* the desktop: drives and Recycle Bin */
        DWORD drives = (flags & SHCONTF_FOLDERS) ? GetLogicalDrives() : 0;
        for (int d = 0; d < 26; d++)
            if (drives & (1u << d)) {
                WCHAR root[4] = { (WCHAR)('A' + d), ':', '\\', 0 };
                if (!en_push_path(e, root, &cap)) { en_rel(e); return E_OUTOFMEMORY_; }
            }
        if (flags & SHCONTF_FOLDERS) {
            void *recycle = Shell32RecycleRootPidl();
            if (!recycle || !en_push_pidl(e, recycle, &cap)) {
                if (recycle) LocalFree(recycle);
                en_rel(e);
                return E_OUTOFMEMORY_;
            }
            LocalFree(recycle);
        }
    } else {
        WCHAR pat[MAX_PATH + 2];
        int pl = glen(f->path);
        if (pl + 3 >= MAX_PATH) { en_rel(e); return E_INVALIDARG_; }
        wput(pat, f->path, pl);
        if (pat[pl - 1] != '\\') pat[pl++] = '\\';
        pat[pl] = '*'; pat[pl + 1] = 0;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) {
            DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND) { en_rel(e); return HR_WIN32(error); }
        } else {
            DWORD error = ERROR_SUCCESS;
            do {
                if (fd.cFileName[0] == '.' && (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2]))) continue;
                BOOL dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                if (!(flags & (dir ? SHCONTF_FOLDERS : SHCONTF_NONFOLDERS))) continue;
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) && !(flags & SHCONTF_INCLUDEHIDDEN)) continue;
                int nl = glen(fd.cFileName);
                if (pl + nl >= MAX_PATH) continue;
                wput(pat + pl, fd.cFileName, nl + 1);
                if (!en_push_path(e, pat, &cap)) { error = ERROR_NOT_ENOUGH_MEMORY; break; }
            } while (FindNextFileW(h, &fd));
            if (!error && GetLastError() != ERROR_NO_MORE_FILES) error = GetLastError();
            FindClose(h);
            if (error) { en_rel(e); return HR_WIN32(error); }
        }
    }
    *out = e;
    return S_OK;
}

static HRESULT WINAPI f_bind(Folder *f, const void *pidl, void *bc, REFIID iid, void **out)
{
    (void)bc;
    if (!out) return E_POINTER_;
    *out = NULL;
    if (f->kind == FOLDER_RECYCLE_BIN) return HR_WIN32(ERROR_DIRECTORY);
    BOOL is_root = FALSE;
    WCHAR entry_id[SHELL32_RECYCLE_ID_CAP];
    if (Shell32RecycleDecodePidl(pidl, TRUE, &is_root, entry_id)) {
        if (f->path[0] || !is_root) return HR_WIN32(ERROR_DIRECTORY);
        Folder *recycle = recycle_folder_new();
        if (!recycle) return E_OUTOFMEMORY_;
        HRESULT hr = recycle->v->qi(recycle, iid, out);
        recycle->v->rel(recycle);
        return hr;
    }
    if (Shell32RecycleIsPidl(pidl)) return E_INVALIDARG_;
    WCHAR p[MAX_PATH];
    pidl_path(pidl, p);
    if (!p[0]) return E_INVALIDARG_;
    if (!(item_attrs(p) & SFGAO_FOLDER)) return HR_WIN32(ERROR_DIRECTORY);
    Folder *c = folder_new(p);
    if (!c) return E_OUTOFMEMORY_;
    HRESULT hr = c->v->qi(c, iid, out);
    c->v->rel(c);
    return hr;
}

static HRESULT WINAPI f_bindstg(Folder *f, const void *pidl, void *bc, REFIID iid, void **out)
{
    (void)f; (void)pidl; (void)bc; (void)iid;
    if (out) *out = NULL;
    return E_NOTIMPL_;
}

/* Folders first, then by name, as Explorer sorts (the HRESULT's code is
 * negative, 0 or positive) */
static HRESULT WINAPI f_compare(Folder *f, LPARAM how, const void *a, const void *b)
{
    (void)how;
    if (f->kind == FOLDER_RECYCLE_BIN) {
        BOOL root_a = FALSE, root_b = FALSE;
        WCHAR id_a[SHELL32_RECYCLE_ID_CAP], id_b[SHELL32_RECYCLE_ID_CAP];
        if (!Shell32RecycleDecodePidl(a, TRUE, &root_a, id_a) || root_a ||
            !Shell32RecycleDecodePidl(b, TRUE, &root_b, id_b) || root_b)
            return (HRESULT)(SHORT)-1;
        WCHAR name_a[MAX_PATH], name_b[MAX_PATH];
        if (FAILED(recycle_query_id(id_a, name_a, NULL, NULL, NULL)) ||
            FAILED(recycle_query_id(id_b, name_b, NULL, NULL, NULL)))
            return (HRESULT)(SHORT)-1;
        int compare = CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE,
                                     name_a, -1, name_b, -1) - CSTR_EQUAL;
        return (HRESULT)(SHORT)(compare < 0 ? -1 : compare > 0);
    }
    if (Shell32RecycleIsPidl(a) || Shell32RecycleIsPidl(b))
        return (HRESULT)(SHORT)-1;
    if (f->kind == FOLDER_FILESYSTEM && !f->path[0]) {
        BOOL root_a = FALSE, root_b = FALSE;
        BOOL recycle_a = Shell32RecycleDecodePidl(a, TRUE, &root_a, NULL) && root_a;
        BOOL recycle_b = Shell32RecycleDecodePidl(b, TRUE, &root_b, NULL) && root_b;
        if (recycle_a || recycle_b)
            return (HRESULT)(SHORT)(recycle_a == recycle_b ? 0 : recycle_a ? 1 : -1);
    }
    WCHAR pa[MAX_PATH], pb[MAX_PATH];
    pidl_path(a, pa);
    pidl_path(b, pb);
    int da = (item_attrs(pa) & SFGAO_FOLDER) != 0, db = (item_attrs(pb) & SFGAO_FOLDER) != 0;
    int r = da != db ? db - da : CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, pa, -1, pb, -1) - CSTR_EQUAL;
    return (HRESULT)(USHORT)(SHORT)(r < 0 ? -1 : r > 0);
}

static HRESULT WINAPI f_view(Folder *f, HWND w, REFIID iid, void **out)
{
    (void)w;
    if (out) *out = NULL;
    static const GUID IID_IContextMenu_ = {0x000214e4, 0x0000, 0x0000,
                                          {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    if (!out) return E_POINTER_;
    if (!same_guid(iid, &IID_IContextMenu_)) return E_NOINTERFACE_;
    if (f->kind != FOLDER_FILESYSTEM || !f->path[0]) return E_NOTIMPL_;
    return shell_context_background_create(f->path, iid, out);
}

static HRESULT WINAPI f_attrs(Folder *f, UINT n, const void **items, ULONG *inout)
{
    if (!inout) return E_POINTER_;
    ULONG all = ~0u;
    for (UINT i = 0; i < n; i++) {
        all &= pidl_attrs_for_folder(f, items ? items[i] : NULL);
    }
    ULONG folder_attrs = f->kind == FOLDER_RECYCLE_BIN
                             ? SFGAO_FOLDER | SFGAO_HASSUBFOLDER
                             : SFGAO_FOLDER | SFGAO_HASSUBFOLDER | SFGAO_FILESYSANCESTOR;
    *inout &= n ? all : folder_attrs;
    return S_OK;
}

static BOOL path_is_child(LPCWSTR parent, LPCWSTR path)
{
    if (!parent || !path || !*path) return FALSE;
    if (!*parent) return glen(path) == 3 && path[1] == L':' && path[2] == L'\\';
    int parent_length = glen(parent);
    while (parent_length > 3 && parent[parent_length - 1] == L'\\') --parent_length;
    if (CompareStringOrdinal(parent, parent_length, path, parent_length, TRUE) != CSTR_EQUAL)
        return FALSE;
    int path_length = glen(path);
    int leaf = parent_length;
    if (parent_length == 3 && parent[1] == L':') {
        if (path_length <= parent_length) return FALSE;
    } else {
        if (path_length <= parent_length || path[parent_length] != L'\\') return FALSE;
        leaf++;
    }
    if (leaf >= path_length) return FALSE;
    for (int i = leaf; i < path_length; ++i)
        if (path[i] == L'\\' || path[i] == L'/') return FALSE;
    return TRUE;
}

/* This filesystem namespace emits one SHITEMID per path.  Reject truncated,
   chained, or unterminated caller PIDLs before decoding the path. */
static BOOL pidl_single_path(const void *pidl, WCHAR *out)
{
    if (!pidl || !out) return FALSE;
    const BYTE *bytes = pidl;
    WORD cb = *(const WORD *)bytes;
    if (cb < 4 || (cb & 1) || cb > 2 + 2 * MAX_PATH) return FALSE;
    if (*(const WORD *)(bytes + cb) != 0) return FALSE;
    const WCHAR *text = (const WCHAR *)(bytes + 2);
    UINT capacity = (cb - 2) / sizeof(WCHAR);
    UINT length = 0;
    while (length < capacity && text[length]) ++length;
    if (!length || length == capacity) return FALSE;
    for (UINT i = 0; i <= length; ++i) out[i] = text[i];
    return TRUE;
}

static HRESULT WINAPI f_uiobj(Folder *f, HWND w, UINT n, const void **items, REFIID iid, UINT *res, void **out)
{
    (void)w; (void)res;
    if (!out) return E_POINTER_;
    *out = NULL;
    static const GUID IID_IContextMenu_ = {0x000214e4, 0x0000, 0x0000,
                                          {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    if (!same_guid(iid, &IID_IContextMenu_)) return E_NOINTERFACE_;
    if (f->kind == FOLDER_FILESYSTEM && !f->path[0] && n == 1 && items) {
        BOOL is_root = FALSE;
        WCHAR entry_id[SHELL32_RECYCLE_ID_CAP];
        if (Shell32RecycleDecodePidl(items[0], TRUE, &is_root, entry_id) && is_root)
            return Shell32RecycleCreateContextMenu(TRUE, 0, NULL, iid, out);
    }
    if (f->kind == FOLDER_RECYCLE_BIN) {
        if (n && !items) return E_INVALIDARG_;
        if (n > 512 || (SIZE_T)n > SIZE_MAX / sizeof(LPCWSTR)) return E_OUTOFMEMORY_;
        if (!n) return Shell32RecycleCreateContextMenu(TRUE, 0, NULL, iid, out);
        LPCWSTR *ids = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n * sizeof(*ids));
        WCHAR (*storage)[SHELL32_RECYCLE_ID_CAP] = HeapAlloc(
            GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)n * sizeof(*storage));
        if (!ids || !storage) {
            if (ids) HeapFree(GetProcessHeap(), 0, ids);
            if (storage) HeapFree(GetProcessHeap(), 0, storage);
            return E_OUTOFMEMORY_;
        }
        HRESULT hr = S_OK;
        for (UINT i = 0; i < n; ++i) {
            BOOL is_root = FALSE;
            if (!Shell32RecycleDecodePidl(items[i], TRUE, &is_root, storage[i]) || is_root ||
                FAILED(recycle_query_id(storage[i], NULL, NULL, NULL, NULL))) {
                hr = E_INVALIDARG_;
                break;
            }
            ids[i] = storage[i];
        }
        if (SUCCEEDED(hr)) hr = Shell32RecycleCreateContextMenu(FALSE, n, ids, iid, out);
        HeapFree(GetProcessHeap(), 0, storage);
        HeapFree(GetProcessHeap(), 0, ids);
        return hr;
    }
    if (!n || !items) return E_INVALIDARG_;
    if ((SIZE_T)n > SIZE_MAX / (MAX_PATH * sizeof(WCHAR)) ||
        (SIZE_T)n > SIZE_MAX / sizeof(LPCWSTR)) return E_OUTOFMEMORY_;
    WCHAR (*paths)[MAX_PATH] = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                        (SIZE_T)n * sizeof(*paths));
    LPCWSTR *pointers = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n * sizeof(*pointers));
    if (!paths || !pointers) {
        if (paths) HeapFree(GetProcessHeap(), 0, paths);
        if (pointers) HeapFree(GetProcessHeap(), 0, pointers);
        return E_OUTOFMEMORY_;
    }
    HRESULT hr = S_OK;
    for (UINT i = 0; i < n; ++i) {
        if (Shell32RecycleIsPidl(items[i])) { hr = E_INVALIDARG_; break; }
        if (!pidl_single_path(items[i], paths[i]) ||
            !path_is_child(f->path, paths[i]) || item_attrs(paths[i]) == 0) {
            hr = E_INVALIDARG_;
            break;
        }
        pointers[i] = paths[i];
    }
    if (SUCCEEDED(hr)) hr = shell_context_menu_create(n, pointers, iid, out);
    HeapFree(GetProcessHeap(), 0, paths);
    HeapFree(GetProcessHeap(), 0, pointers);
    return hr;
}

static HRESULT WINAPI f_name(Folder *f, const void *pidl, DWORD flags, StrRet *out)
{
    if (!out) return E_POINTER_;
    BOOL is_root = FALSE;
    WCHAR entry_id[SHELL32_RECYCLE_ID_CAP];
    if (Shell32RecycleDecodePidl(pidl, TRUE, &is_root, entry_id)) {
        WCHAR display[MAX_PATH];
        WCHAR parsing[MAX_PATH + 48];
        LPCWSTR source;
        if (is_root) {
            source = (flags & SHGDN_FORPARSING)
                         ? L"::{645FF040-5081-101B-9F08-00AA002F954E}"
                         : L"Recycle Bin";
        } else {
            HRESULT hr = recycle_query_id(entry_id, display, NULL, NULL, NULL);
            if (FAILED(hr)) return hr;
            if (!(flags & SHGDN_FORPARSING)) source = display;
            else {
                wsprintfW(parsing, L"::{645FF040-5081-101B-9F08-00AA002F954E}\\%ls", entry_id);
                source = parsing;
            }
        }
        int length = glen(source);
        WCHAR *copy = HeapAlloc(GetProcessHeap(), 0, 2 * ((SIZE_T)length + 1));
        if (!copy) return E_OUTOFMEMORY_;
        wput(copy, source, length + 1);
        out->uType = STRRET_WSTR;
        out->pOleStr = copy;
        return S_OK;
    }
    if (Shell32RecycleIsPidl(pidl)) return E_INVALIDARG_;
    (void)f;
    WCHAR p[MAX_PATH], shown[MAX_PATH + 32];
    pidl_path(pidl, p);
    const WCHAR *s = p;
    if (!(flags & SHGDN_FORPARSING)) {
        int n = glen(p);
        if (n == 3 && p[1] == ':' && p[2] == '\\') {      /* a drive: its label, as Explorer names it */
            WCHAR label[MAX_PATH];
            label[0] = 0;
            GetVolumeInformationW(p, label, MAX_PATH, NULL, NULL, NULL, NULL, 0);
            const WCHAR *l = label[0] ? label : L"Local Disk";
            int k = 0;
            while (*l && k < MAX_PATH) shown[k++] = *l++;
            shown[k++] = ' '; shown[k++] = '('; shown[k++] = p[0]; shown[k++] = ':'; shown[k++] = ')'; shown[k] = 0;
            s = shown;
        } else {
            while (n > 0 && p[n - 1] != '\\') n--;
            s = p + n;
        }
    }
    int n = glen(s);
    WCHAR *c = HeapAlloc(GetProcessHeap(), 0, 2 * ((SIZE_T)n + 1));        /* (CoTaskMemFree frees it: the same heap) */
    if (!c) return E_OUTOFMEMORY_;
    wput(c, s, n + 1);
    out->uType = STRRET_WSTR;
    out->pOleStr = c;
    return S_OK;
}

static HRESULT WINAPI f_setname(Folder *f, HWND w, const void *pidl, LPCWSTR name, DWORD flags, void **out)
{
    (void)f; (void)w; (void)pidl; (void)name; (void)flags;
    if (out) *out = NULL;
    return E_NOTIMPL_;
}

static const struct FolderVtbl g_folder_vtbl = {
    f_qi, f_add, f_rel, f_parse, f_enum, f_bind, f_bindstg, f_compare, f_view, f_attrs, f_uiobj, f_name, f_setname
};

SHSTDAPI_(HRESULT) SHGetDesktopFolder(void **out)
{
    if (!out) return E_POINTER_;
    *out = folder_new(L"");
    return *out ? S_OK : E_OUTOFMEMORY_;
}

/* The folder holding an ID list's item, and that item (within the list):
 * the item's directory, or the desktop for a drive */
SHSTDAPI_(HRESULT) SHBindToParent(const void *pidl, REFIID iid, void **out, const void **last)
{
    if (out) *out = NULL;
    if (last) *last = NULL;
    if (!pidl || !out) return E_INVALIDARG_;
    BOOL is_root = FALSE;
    WCHAR entry_id[SHELL32_RECYCLE_ID_CAP];
    if (Shell32RecycleDecodePidl(pidl, FALSE, &is_root, entry_id)) {
        const BYTE *bytes = pidl;
        const BYTE *child = bytes;
        Folder *parent;
        if (is_root) {
            parent = folder_new(L"");
        } else {
            child += *(const WORD *)bytes;
            if (!*(const WORD *)child || child[2] != SHELL32_RECYCLE_PIDL_ENTRY)
                return E_INVALIDARG_;
            parent = recycle_folder_new();
        }
        if (!parent) return E_OUTOFMEMORY_;
        HRESULT hr = parent->v->qi(parent, iid, out);
        parent->v->rel(parent);
        if (SUCCEEDED(hr) && last) *last = child;
        return hr;
    }
    if (Shell32RecycleIsPidl(pidl)) return E_INVALIDARG_;
    const BYTE *p = pidl, *item = NULL;
    for (; *(const WORD *)p; p += *(const WORD *)p) item = p;
    WCHAR path[MAX_PATH];
    pidl_path(pidl, path);
    if (!item || !path[0]) return E_INVALIDARG_;
    int n = glen(path);
    if (n > 3 && path[n - 1] == '\\') n--;
    while (n > 0 && path[n - 1] != '\\') n--;
    if (n > 3) n--;                                      /* "C:\dir\x" -> "C:\dir"; "C:\x" -> "C:\" */
    path[n == 3 && path[1] == ':' && glen(path) == 3 ? 0 : n] = 0;
    Folder *f = folder_new(path);
    if (!f) return E_OUTOFMEMORY_;
    HRESULT hr = f->v->qi(f, iid, out);
    f->v->rel(f);
    if (SUCCEEDED(hr) && last) *last = item;
    return hr;
}
