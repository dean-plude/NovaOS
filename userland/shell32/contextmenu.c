/* Canonical filesystem IContextMenu provider for Shell namespace items. */
#define NOVA_BUILD_SHELL32
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

#define E_NOINTERFACE_ ((HRESULT)0x80004002L)
#define E_POINTER_     ((HRESULT)0x80004003L)
#define E_INVALIDARG_  ((HRESULT)0x80070057L)
#define E_OUTOFMEMORY_ ((HRESULT)0x8007000EL)
#define E_FAIL_        ((HRESULT)0x80004005L)
#define E_NOTIMPL_     ((HRESULT)0x80004001L)
#define HR_WIN32(e)    ((HRESULT)(0x80070000L | (e)))

static const GUID IID_IUnknown_ = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

typedef struct ShellContextMenu {
    IContextMenu iface;
    LONG refs;
    UINT item_count;
    UINT command_count;
    WCHAR paths[1][MAX_PATH];
} ShellContextMenu;

static BOOL same_guid(REFIID left, const GUID *right)
{
    const BYTE *a = (const BYTE *)left, *b = (const BYTE *)right;
    for (UINT i = 0; i < sizeof(GUID); ++i) if (a[i] != b[i]) return FALSE;
    return TRUE;
}

static HRESULT STDMETHODCALLTYPE context_query_interface(IContextMenu *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER_;
    *out = NULL;
    if (!same_guid(iid, &IID_IUnknown_) && !same_guid(iid, &IID_IContextMenu))
        return E_NOINTERFACE_;
    *out = iface;
    iface->lpVtbl->AddRef(iface);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE context_add_ref(IContextMenu *iface)
{
    ShellContextMenu *menu = (ShellContextMenu *)iface;
    return (ULONG)InterlockedIncrement(&menu->refs);
}

static ULONG STDMETHODCALLTYPE context_release(IContextMenu *iface)
{
    ShellContextMenu *menu = (ShellContextMenu *)iface;
    LONG refs = InterlockedDecrement(&menu->refs);
    if (!refs) HeapFree(GetProcessHeap(), 0, menu);
    return (ULONG)refs;
}

static HRESULT STDMETHODCALLTYPE context_query_menu(IContextMenu *iface, HMENU target, UINT index,
                                                      UINT first, UINT last, UINT flags)
{
    ShellContextMenu *menu = (ShellContextMenu *)iface;
    /* A failed/empty query must not leave command IDs from an older menu live. */
    menu->command_count = 0;
    if (!target) return E_INVALIDARG_;
    if (flags & (CMF_DEFAULTONLY | CMF_NOVERBS)) return S_OK;
    if (last < first) return S_OK;
    UINT needed = menu->item_count == 1 ? 2 : 1;
    if ((UINT_PTR)last - first + 1 < needed || first > UINT_MAX - needed ||
        index > UINT_MAX - needed)
        return S_OK;

    BOOL open = menu->item_count == 1;
    if (open && !InsertMenuW(target, index, MF_BYPOSITION | MF_STRING, first, L"Open"))
        return HR_WIN32(GetLastError());
    UINT copy_index = index + (open ? 1u : 0u);
    if (!InsertMenuW(target, copy_index, MF_BYPOSITION | MF_STRING,
                     first + (open ? 1u : 0u), L"Copy")) {
        DWORD error = GetLastError();
        if (open) DeleteMenu(target, index, MF_BYPOSITION);
        return HR_WIN32(error);
    }
    menu->command_count = needed;
    return (HRESULT)needed;
}

static BOOL ascii_equal(LPCSTR left, LPCSTR right)
{
    if (!left || !right) return FALSE;
    while (*left && *right) {
        char a = *left++, b = *right++;
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b) return FALSE;
    }
    return *left == *right;
}

static BOOL wide_equal(LPCWSTR left, LPCWSTR right)
{
    return left && right && CompareStringOrdinal(left, -1, right, -1, TRUE) == CSTR_EQUAL;
}

static UINT resolve_verb(LPCMINVOKECOMMANDINFO info)
{
    BOOL has_wide = (info->fMask & CMIC_MASK_UNICODE) &&
                    info->cbSize >= sizeof(CMINVOKECOMMANDINFOEX);
    ULONG_PTR raw = (ULONG_PTR)info->lpVerb;
    if (info->lpVerb && !(raw >> 16)) return (UINT)raw;
    if (has_wide) {
        LPCWSTR verb = ((LPCMINVOKECOMMANDINFOEX)info)->lpVerbW;
        ULONG_PTR raw_wide = (ULONG_PTR)verb;
        if (verb && !(raw_wide >> 16)) return (UINT)raw_wide;
        if (wide_equal(verb, L"open")) return 0;
        if (wide_equal(verb, L"copy")) return 1;
    }
    if (ascii_equal(info->lpVerb, "open")) return 0;
    if (ascii_equal(info->lpVerb, "copy")) return 1;
    return UINT_MAX;
}

static HRESULT copy_paths_to_clipboard(ShellContextMenu *menu, HWND owner)
{
    SIZE_T chars = 1;
    for (UINT i = 0; i < menu->item_count; ++i) {
        SIZE_T n = lstrlenW(menu->paths[i]);
        if (chars > SIZE_MAX - n - 1) return E_OUTOFMEMORY_;
        chars += n + 1;
    }
    if (chars > (SIZE_MAX - sizeof(DROPFILES)) / sizeof(WCHAR)) return E_OUTOFMEMORY_;
    SIZE_T bytes = sizeof(DROPFILES) + chars * sizeof(WCHAR);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!data) return E_OUTOFMEMORY_;
    DROPFILES *drop = GlobalLock(data);
    if (!drop) { GlobalFree(data); return E_OUTOFMEMORY_; }
    drop->pFiles = sizeof(*drop);
    drop->fWide = TRUE;
    WCHAR *out = (WCHAR *)(drop + 1);
    for (UINT i = 0; i < menu->item_count; ++i) {
        SIZE_T n = lstrlenW(menu->paths[i]);
        for (SIZE_T j = 0; j <= n; ++j) out[j] = menu->paths[i][j];
        out += n + 1;
    }
    GlobalUnlock(data);
    if (!OpenClipboard(owner)) { GlobalFree(data); return HR_WIN32(GetLastError()); }
    BOOL ok = EmptyClipboard() && SetClipboardData(CF_HDROP, data);
    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    CloseClipboard();
    if (!ok) { GlobalFree(data); return HR_WIN32(error); }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE context_invoke(IContextMenu *iface, LPCMINVOKECOMMANDINFO info)
{
    ShellContextMenu *menu = (ShellContextMenu *)iface;
    if (!info) return E_POINTER_;
    if (info->cbSize < sizeof(CMINVOKECOMMANDINFO)) return E_INVALIDARG_;
    UINT verb = resolve_verb(info);
    if (verb >= menu->command_count) return E_INVALIDARG_;
    if (verb == 1) return copy_paths_to_clipboard(menu, info->hwnd);

    SHELLEXECUTEINFOW execute = {
        .cbSize = sizeof(execute),
        .hwnd = info->hwnd,
        .lpVerb = L"open",
        .lpFile = menu->paths[0],
        .nShow = info->nShow ? info->nShow : SW_SHOWNORMAL,
    };
    return ShellExecuteExW(&execute) ? S_OK : HR_WIN32(GetLastError());
}

static HRESULT STDMETHODCALLTYPE context_get_command_string(IContextMenu *iface, UINT_PTR id,
                                                               UINT type, UINT *reserved,
                                                               LPSTR output, UINT capacity)
{
    ShellContextMenu *menu = (ShellContextMenu *)iface;
    (void)reserved;
    if (!output) return E_POINTER_;
    if (capacity == 0) return E_INVALIDARG_;
    if (id >= menu->command_count) return E_INVALIDARG_;
    LPCSTR verb_a = id == 0 ? "open" : "copy";
    LPCWSTR verb_w = id == 0 ? L"open" : L"copy";
    LPCSTR help_a = id == 0 ? "Open the selected item" : "Copy the selected path(s)";
    LPCWSTR help_w = id == 0 ? L"Open the selected item" : L"Copy the selected path(s)";
    switch (type) {
    case GCS_VERBA:
        lstrcpynA(output, verb_a, capacity);
        return S_OK;
    case GCS_HELPTEXTA:
        lstrcpynA(output, help_a, capacity);
        return S_OK;
    case GCS_VERBW:
        lstrcpynW((LPWSTR)output, verb_w, capacity);
        return S_OK;
    case GCS_HELPTEXTW:
        lstrcpynW((LPWSTR)output, help_w, capacity);
        return S_OK;
    case GCS_VALIDATEA:
    case GCS_VALIDATEW:
        output[0] = 0;
        return S_OK;
    default:
        output[0] = 0;
        return E_NOTIMPL_;
    }
}

static const IContextMenuVtbl context_vtbl = {
    context_query_interface,
    context_add_ref,
    context_release,
    context_query_menu,
    context_invoke,
    context_get_command_string,
};

HRESULT shell_context_menu_create(UINT count, LPCWSTR const *paths, REFIID iid, void **out)
{
    if (!out) return E_POINTER_;
    *out = NULL;
    if (!count || !paths || !iid) return E_INVALIDARG_;
    if (!same_guid(iid, &IID_IContextMenu) && !same_guid(iid, &IID_IUnknown_))
        return E_NOINTERFACE_;
    if (count > (SIZE_MAX - sizeof(ShellContextMenu)) / sizeof(((ShellContextMenu *)0)->paths[0]))
        return E_OUTOFMEMORY_;
    SIZE_T bytes = sizeof(ShellContextMenu) + (SIZE_T)(count - 1) * sizeof(((ShellContextMenu *)0)->paths[0]);
    ShellContextMenu *menu = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes);
    if (!menu) return E_OUTOFMEMORY_;
    menu->iface.lpVtbl = &context_vtbl;
    menu->refs = 1;
    menu->item_count = count;
    for (UINT i = 0; i < count; ++i) {
        if (!paths[i] || !paths[i][0] || lstrlenW(paths[i]) >= MAX_PATH) {
            HeapFree(GetProcessHeap(), 0, menu);
            return E_INVALIDARG_;
        }
        lstrcpynW(menu->paths[i], paths[i], MAX_PATH);
    }
    *out = &menu->iface;
    return S_OK;
}

