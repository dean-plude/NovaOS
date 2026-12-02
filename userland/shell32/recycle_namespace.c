/* Typed PIDLs and context menus for the virtual Recycle Bin namespace. */
#define NOVA_BUILD_SHELL32
#include "recycle_namespace.h"

#include <shellapi.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>

#define E_POINTER_     ((HRESULT)0x80004003L)
#define E_INVALIDARG_  ((HRESULT)0x80070057L)
#define E_NOINTERFACE_ ((HRESULT)0x80004002L)
#define E_OUTOFMEMORY_ ((HRESULT)0x8007000EL)
#define E_NOTIMPL_     ((HRESULT)0x80004001L)
#define HR_WIN32(e)    ((HRESULT)(0x80070000L | (e)))

typedef struct {
    WORD cb;
    BYTE kind;
    BYTE reserved;
    WCHAR value[1];
} RecycleItemId;

static const GUID IID_IUnknown_ = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID CLSID_RecycleBinFolder_ = {
    0x645ff040, 0x5081, 0x101b, {0x9f, 0x08, 0x00, 0xaa, 0x00, 0x2f, 0x95, 0x4e}
};

static UINT wide_length(LPCWSTR text)
{
    UINT length = 0;
    if (text) while (text[length]) ++length;
    return length;
}

static BOOL recycle_id_valid(LPCWSTR id)
{
    if (!id || wide_length(id) != SHELL32_RECYCLE_ID_CHARS || id[0] != L'R') return FALSE;
    for (UINT i = 1; i < SHELL32_RECYCLE_ID_CHARS; ++i) {
        WCHAR c = id[i];
        if (!((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'F'))) return FALSE;
    }
    return TRUE;
}

static void *make_item(BYTE kind, LPCWSTR value)
{
    UINT length = wide_length(value);
    if ((kind == SHELL32_RECYCLE_PIDL_ROOT && length != 0) ||
        (kind == SHELL32_RECYCLE_PIDL_ENTRY && !recycle_id_valid(value))) return NULL;
    SIZE_T cb_size = sizeof(WORD) + 2 + ((SIZE_T)length + 1) * sizeof(WCHAR);
    if (cb_size > UINT16_MAX) return NULL;
    SIZE_T bytes = cb_size + sizeof(WORD);
    BYTE *memory = LocalAlloc(LMEM_ZEROINIT, bytes);
    if (!memory) return NULL;
    RecycleItemId *item = (RecycleItemId *)memory;
    item->cb = (WORD)cb_size;
    item->kind = kind;
    for (UINT i = 0; i <= length; ++i) item->value[i] = value[i];
    return memory;
}

void *Shell32RecycleRootPidl(void)
{
    return make_item(SHELL32_RECYCLE_PIDL_ROOT, L"");
}

void *Shell32RecycleEntryPidl(LPCWSTR entry_id)
{
    return make_item(SHELL32_RECYCLE_PIDL_ENTRY, entry_id);
}

void *Shell32RecycleAbsoluteEntryPidl(LPCWSTR entry_id)
{
    BYTE *root = Shell32RecycleRootPidl();
    BYTE *entry = Shell32RecycleEntryPidl(entry_id);
    if (!root || !entry) {
        if (root) LocalFree(root);
        if (entry) LocalFree(entry);
        return NULL;
    }
    WORD root_cb = *(WORD *)root;
    WORD entry_cb = *(WORD *)entry;
    SIZE_T total = (SIZE_T)root_cb + entry_cb + sizeof(WORD);
    BYTE *absolute = LocalAlloc(LMEM_ZEROINIT, total);
    if (absolute) {
        CopyMemory(absolute, root, root_cb);
        CopyMemory(absolute + root_cb, entry, entry_cb);
    }
    LocalFree(root);
    LocalFree(entry);
    return absolute;
}

static BOOL decode_item(const BYTE *item, WORD cb, BYTE expected_kind, WCHAR *value,
                        UINT capacity)
{
    if (!item || cb < 6 || (cb & 1) || item[2] != expected_kind || item[3] != 0)
        return FALSE;
    UINT units = (cb - 4) / sizeof(WCHAR);
    const WCHAR *text = (const WCHAR *)(item + 4);
    UINT length = 0;
    while (length < units && text[length]) ++length;
    if (length == units || length + 1 != units || length >= capacity) return FALSE;
    if (expected_kind == SHELL32_RECYCLE_PIDL_ROOT && length != 0) return FALSE;
    if (expected_kind == SHELL32_RECYCLE_PIDL_ENTRY && !recycle_id_valid(text)) return FALSE;
    if (value) {
        for (UINT i = 0; i <= length; ++i) value[i] = text[i];
    }
    return TRUE;
}

BOOL Shell32RecycleDecodePidl(const void *pidl, BOOL allow_relative, BOOL *is_root,
                              WCHAR entry_id[SHELL32_RECYCLE_ID_CAP])
{
    if (is_root) *is_root = FALSE;
    if (entry_id) entry_id[0] = 0;
    if (!pidl) return FALSE;
    const BYTE *first = pidl;
    WORD first_cb = *(const WORD *)first;
    if (first_cb < 6 || first_cb > 2 + 2 + SHELL32_RECYCLE_ID_CAP * 2 || (first_cb & 1))
        return FALSE;
    WORD next_cb = *(const WORD *)(first + first_cb);
    if (allow_relative && first[2] == SHELL32_RECYCLE_PIDL_ENTRY && next_cb == 0) {
        if (!decode_item(first, first_cb, SHELL32_RECYCLE_PIDL_ENTRY, entry_id,
                         SHELL32_RECYCLE_ID_CAP)) return FALSE;
        if (is_root) *is_root = FALSE;
        return TRUE;
    }
    if (!decode_item(first, first_cb, SHELL32_RECYCLE_PIDL_ROOT, NULL, 1)) return FALSE;
    if (next_cb == 0) {
        if (is_root) *is_root = TRUE;
        return TRUE;
    }
    if (next_cb < 6 || next_cb > 2 + 2 + SHELL32_RECYCLE_ID_CAP * 2 || (next_cb & 1))
        return FALSE;
    const BYTE *second = first + first_cb;
    if (!decode_item(second, next_cb, SHELL32_RECYCLE_PIDL_ENTRY, entry_id,
                     SHELL32_RECYCLE_ID_CAP)) return FALSE;
    if (*(const WORD *)(second + next_cb) != 0) return FALSE;
    if (is_root) *is_root = FALSE;
    return TRUE;
}

BOOL Shell32RecycleIsPidl(const void *pidl)
{
    if (!pidl) return FALSE;
    const BYTE *item = pidl;
    for (UINT count = 0; count < 2; ++count) {
        WORD cb = *(const WORD *)item;
        if (cb == 0) break;
        if (cb >= 4 && (item[2] == SHELL32_RECYCLE_PIDL_ROOT ||
                        item[2] == SHELL32_RECYCLE_PIDL_ENTRY)) return TRUE;
        if (cb < sizeof(WORD) || (cb & 1)) break;
        item += cb;
    }
    return Shell32RecycleDecodePidl(pidl, TRUE, NULL, NULL);
}

HRESULT Shell32RecycleLookup(LPCWSTR entry_id, WCHAR display_name[MAX_PATH],
                             WCHAR original_path[MAX_PATH], ULONGLONG *bytes,
                             DWORD *attributes)
{
    if (!recycle_id_valid(entry_id)) return E_INVALIDARG_;
    for (UINT index = 0; index < 65536; ++index) {
        WCHAR candidate[SHELL32_RECYCLE_ID_CAP], candidate_name[MAX_PATH];
        WCHAR candidate_path[MAX_PATH];
        ULONGLONG candidate_bytes = 0;
        DWORD candidate_attributes = 0;
        HRESULT hr = Shell32RecycleQuery(NULL, TRUE, index, candidate, candidate_name,
                                         candidate_path, &candidate_bytes,
                                         &candidate_attributes);
        if (hr == HR_WIN32(ERROR_NO_MORE_FILES)) return HR_WIN32(ERROR_FILE_NOT_FOUND);
        if (FAILED(hr)) return hr;
        if (CompareStringOrdinal(candidate, -1, entry_id, -1, TRUE) != CSTR_EQUAL) continue;
        if (display_name) lstrcpynW(display_name, candidate_name, MAX_PATH);
        if (original_path) lstrcpynW(original_path, candidate_path, MAX_PATH);
        if (bytes) *bytes = candidate_bytes;
        if (attributes) *attributes = candidate_attributes;
        return S_OK;
    }
    return HR_WIN32(ERROR_FILE_NOT_FOUND);
}

HRESULT Shell32RecycleParseDisplayName(LPCWSTR name, void **pidl)
{
    if (!pidl) return E_POINTER_;
    *pidl = NULL;
    if (!name) return E_INVALIDARG_;
    static const WCHAR root_name[] = L"::{645FF040-5081-101B-9F08-00AA002F954E}";
    UINT root_length = (UINT)(sizeof(root_name) / sizeof(root_name[0]) - 1);
    for (UINT i = 0; i < root_length; ++i) {
        if (!name[i]) return S_FALSE;
        WCHAR a = name[i], b = root_name[i];
        if (a >= L'a' && a <= L'z') a -= L'a' - L'A';
        if (b >= L'a' && b <= L'z') b -= L'a' - L'A';
        if (a != b) return S_FALSE;
    }
    if (!name[root_length]) {
        *pidl = Shell32RecycleRootPidl();
        return *pidl ? S_OK : E_OUTOFMEMORY_;
    }
    if (name[root_length] != L'\\') return S_FALSE;
    LPCWSTR id = name + root_length + 1;
    if (!recycle_id_valid(id)) return S_FALSE;
    WCHAR canonical[SHELL32_RECYCLE_ID_CAP];
    for (UINT i = 0; i <= SHELL32_RECYCLE_ID_CHARS; ++i) {
        WCHAR c = id[i];
        canonical[i] = c >= L'a' && c <= L'z' ? c - (L'a' - L'A') : c;
    }
    WCHAR payload[MAX_PATH];
    HRESULT hr = Shell32RecyclePayloadPath(canonical, payload);
    if (FAILED(hr)) return hr;
    *pidl = Shell32RecycleAbsoluteEntryPidl(canonical);
    return *pidl ? S_OK : E_OUTOFMEMORY_;
}

typedef struct RecycleMenu {
    IContextMenu iface;
    LONG references;
    BOOL root;
    UINT count;
    WCHAR ids[1][SHELL32_RECYCLE_ID_CAP];
} RecycleMenu;

static BOOL same_guid(REFIID left, const GUID *right)
{
    const BYTE *a = (const BYTE *)left, *b = (const BYTE *)right;
    for (UINT i = 0; i < sizeof(GUID); ++i) if (a[i] != b[i]) return FALSE;
    return TRUE;
}

static HRESULT STDMETHODCALLTYPE menu_qi(IContextMenu *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER_;
    *out = NULL;
    if (!same_guid(iid, &IID_IUnknown_) && !same_guid(iid, &IID_IContextMenu))
        return E_NOINTERFACE_;
    *out = iface;
    iface->lpVtbl->AddRef(iface);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE menu_addref(IContextMenu *iface)
{
    return (ULONG)InterlockedIncrement(&((RecycleMenu *)iface)->references);
}

static ULONG STDMETHODCALLTYPE menu_release(IContextMenu *iface)
{
    RecycleMenu *menu = (RecycleMenu *)iface;
    LONG references = InterlockedDecrement(&menu->references);
    if (!references) HeapFree(GetProcessHeap(), 0, menu);
    return (ULONG)references;
}

static HRESULT STDMETHODCALLTYPE menu_query_context(IContextMenu *iface, HMENU target, UINT index,
                                                     UINT first, UINT last, UINT flags)
{
    (void)iface;
    if (!target) return E_INVALIDARG_;
    if ((flags & (CMF_NOVERBS | CMF_DEFAULTONLY)) || last < first ||
        first == UINT_MAX || index == UINT_MAX) return S_OK;
    LPCWSTR label = ((RecycleMenu *)iface)->root ? L"Empty Recycle Bin" : L"Restore";
    if (!InsertMenuW(target, index, MF_BYPOSITION | MF_STRING, first, label))
        return HR_WIN32(GetLastError());
    return MAKE_HRESULT(0, 0, 1);
}

static BOOL menu_verb_equal(LPCSTR verb, LPCSTR expected)
{
    if (!verb) return FALSE;
    while (*verb && *expected) {
        char a = *verb++, b = *expected++;
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b) return FALSE;
    }
    return *verb == *expected;
}

static BOOL menu_verb_equal_w(LPCWSTR verb, LPCWSTR expected)
{
    return verb && expected && CompareStringOrdinal(verb, -1, expected, -1, TRUE) == CSTR_EQUAL;
}

static HRESULT STDMETHODCALLTYPE menu_invoke(IContextMenu *iface, LPCMINVOKECOMMANDINFO info)
{
    if (!info || info->cbSize < sizeof(CMINVOKECOMMANDINFO)) return E_INVALIDARG_;
    RecycleMenu *menu = (RecycleMenu *)iface;
    BOOL unicode = (info->fMask & CMIC_MASK_UNICODE) &&
                   info->cbSize >= sizeof(CMINVOKECOMMANDINFOEX);
    ULONG_PTR raw = (ULONG_PTR)info->lpVerb;
    LPCWSTR wide_verb = unicode ? ((LPCMINVOKECOMMANDINFOEX)info)->lpVerbW : NULL;
    ULONG_PTR wide_raw = (ULONG_PTR)wide_verb;
    BOOL ordinal_zero = (info->lpVerb && !(raw >> 16) && raw == 0) ||
                        (!info->lpVerb && (!wide_verb || !(wide_raw >> 16)));
    LPCSTR ansi_expected = menu->root ? "emptyrecyclebin" : "restore";
    LPCWSTR wide_expected = menu->root ? L"emptyrecyclebin" : L"restore";
    BOOL named = (info->lpVerb && (raw >> 16) &&
                  menu_verb_equal(info->lpVerb, ansi_expected)) ||
                 (wide_verb && (wide_raw >> 16) &&
                  menu_verb_equal_w(wide_verb, wide_expected));
    BOOL command = ordinal_zero || named;
    if (!command) return E_INVALIDARG_;
    if (menu->root)
        return SHEmptyRecycleBinW(info->hwnd, NULL, SHERB_NOCONFIRMATION);
    for (UINT i = 0; i < menu->count; ++i) {
        HRESULT hr = Shell32RecycleRestore(menu->ids[i], NULL);
        if (FAILED(hr)) return hr;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE menu_command_string(IContextMenu *iface, UINT_PTR command,
                                                       UINT type, UINT *reserved, LPSTR text,
                                                       UINT capacity)
{
    (void)reserved;
    RecycleMenu *menu = (RecycleMenu *)iface;
    if (command != 0) return E_INVALIDARG_;
    LPCSTR ansi_verb = menu->root ? "emptyrecyclebin" : "restore";
    LPCWSTR wide_verb = menu->root ? L"emptyrecyclebin" : L"restore";
    if (type == GCS_VALIDATEA || type == GCS_VALIDATEW) return S_OK;
    if (!text || !capacity) return E_INVALIDARG_;
    if (type == GCS_VERBA || type == GCS_HELPTEXTA) {
        LPCSTR source = type == GCS_VERBA ? ansi_verb :
                         (menu->root ? "Empty Recycle Bin" : "Restore selected item");
        UINT i = 0;
        while (source[i] && i + 1 < capacity) { text[i] = source[i]; ++i; }
        text[i] = 0;
        return i + 1 == capacity && source[i] ? HR_WIN32(ERROR_INSUFFICIENT_BUFFER) : S_OK;
    }
    if (type == GCS_VERBW || type == GCS_HELPTEXTW) {
        LPWSTR output = (LPWSTR)text;
        LPCWSTR source = type == GCS_VERBW ? wide_verb :
                         (menu->root ? L"Empty Recycle Bin" : L"Restore selected item");
        UINT i = 0;
        while (source[i] && i + 1 < capacity) { output[i] = source[i]; ++i; }
        output[i] = 0;
        return i + 1 == capacity && source[i] ? HR_WIN32(ERROR_INSUFFICIENT_BUFFER) : S_OK;
    }
    return E_INVALIDARG_;
}

static const IContextMenuVtbl menu_vtable = {
    menu_qi, menu_addref, menu_release, menu_query_context, menu_invoke, menu_command_string
};

HRESULT Shell32RecycleCreateContextMenu(BOOL root, UINT count,
                                        LPCWSTR const *entry_ids,
                                        REFIID iid, void **out)
{
    if (!out) return E_POINTER_;
    *out = NULL;
    if (!iid) return E_INVALIDARG_;
    if ((!root && (!count || !entry_ids)) || (root && count)) return E_INVALIDARG_;
    if ((SIZE_T)count > (SIZE_MAX - sizeof(RecycleMenu)) / sizeof(WCHAR[SHELL32_RECYCLE_ID_CAP]))
        return E_OUTOFMEMORY_;
    SIZE_T bytes = sizeof(RecycleMenu) +
                   (count ? (SIZE_T)(count - 1) * sizeof(WCHAR[SHELL32_RECYCLE_ID_CAP]) : 0);
    RecycleMenu *menu = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes);
    if (!menu) return E_OUTOFMEMORY_;
    menu->iface.lpVtbl = &menu_vtable;
    menu->references = 1;
    menu->root = root;
    menu->count = count;
    for (UINT i = 0; i < count; ++i) {
        if (!recycle_id_valid(entry_ids[i])) {
            HeapFree(GetProcessHeap(), 0, menu);
            return E_INVALIDARG_;
        }
        UINT length = wide_length(entry_ids[i]);
        for (UINT j = 0; j <= length; ++j) menu->ids[i][j] = entry_ids[i][j];
    }
    if (!same_guid(iid, &IID_IContextMenu)) {
        HeapFree(GetProcessHeap(), 0, menu);
        return E_NOINTERFACE_;
    }
    *out = &menu->iface;
    return S_OK;
}
