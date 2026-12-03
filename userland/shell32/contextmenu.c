/* Canonical filesystem IContextMenu provider for Shell namespace items. */
#define NOVA_BUILD_SHELL32
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <limits.h>

#define E_NOINTERFACE_ ((HRESULT)0x80004002L)
#define E_POINTER_     ((HRESULT)0x80004003L)
#define E_INVALIDARG_  ((HRESULT)0x80070057L)
#define E_OUTOFMEMORY_ ((HRESULT)0x8007000EL)
#define E_FAIL_        ((HRESULT)0x80004005L)
#define E_NOTIMPL_     ((HRESULT)0x80004001L)
#define HR_WIN32(e)    ((HRESULT)(0x80070000L | (e)))
#define E_ABORT_       ((HRESULT)0x80004004L)

#define ID_RENAME_EDIT 1001
#define ID_RENAME_OK   1002
#define ID_RENAME_CANCEL 1003

static const GUID IID_IUnknown_ = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

typedef struct ShellContextMenu {
    IContextMenu iface;
    LONG refs;
    UINT item_count;
    UINT command_count;
    BOOL allow_destructive;
    BOOL background;
    BOOL background_can_create;
    WCHAR folder[MAX_PATH];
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
    if (flags & CMF_NOVERBS) return S_OK;
    if (menu->background) {
        if (flags & CMF_DEFAULTONLY) return S_OK;
        UINT needed = menu->background_can_create ? 2u : 1u;
        if (last < first || last - first + 1 < needed || first > UINT_MAX - needed ||
            index > UINT_MAX - needed)
            return S_OK;
        UINT added = 0;
        if (menu->background_can_create) {
            if (!InsertMenuW(target, index, MF_BYPOSITION | MF_STRING,
                             first, L"New folder")) return HR_WIN32(GetLastError());
            ++added;
        }
        if (!InsertMenuW(target, index + added, MF_BYPOSITION | MF_STRING,
                         first + added, L"Refresh")) {
            DWORD error = GetLastError();
            if (added) DeleteMenu(target, index, MF_BYPOSITION);
            return HR_WIN32(error);
        }
        menu->command_count = needed;
        return (HRESULT)needed;
    }
    if (flags & CMF_DEFAULTONLY) {
        /* Open is the default verb for one filesystem item. There is no
         * meaningful single default when this menu represents a selection. */
        if (menu->item_count != 1 || last < first ||
            first == UINT_MAX || index == UINT_MAX)
            return S_OK;
        if (!InsertMenuW(target, index, MF_BYPOSITION | MF_STRING, first, L"Open"))
            return HR_WIN32(GetLastError());
        menu->command_count = 1;
        return 1;
    }
    if (last < first) return S_OK;
    UINT needed = (menu->item_count == 1 ? 2u : 1u) +
                  (menu->allow_destructive ? (menu->item_count == 1 ? 2u : 1u) : 0u);
    if ((UINT_PTR)last - first + 1 < needed || first > UINT_MAX - needed ||
        index > UINT_MAX - needed)
        return S_OK;

    UINT added = 0;
    if (menu->item_count == 1 &&
        InsertMenuW(target, index + added, MF_BYPOSITION | MF_STRING, first + added, L"Open"))
        ++added;
    else if (menu->item_count == 1) goto insert_failed;
    if (InsertMenuW(target, index + added, MF_BYPOSITION | MF_STRING, first + added, L"Copy"))
        ++added;
    else goto insert_failed;
    if (menu->allow_destructive) {
        if (InsertMenuW(target, index + added, MF_BYPOSITION | MF_STRING,
                        first + added, L"Delete"))
            ++added;
        else goto insert_failed;
        if (menu->item_count == 1) {
            if (InsertMenuW(target, index + added, MF_BYPOSITION | MF_STRING,
                            first + added, L"Rename"))
                ++added;
            else goto insert_failed;
        }
    }
    menu->command_count = added;
    return (HRESULT)added;

insert_failed: {
        DWORD error = GetLastError();
        while (added) DeleteMenu(target, index + --added, MF_BYPOSITION);
        return HR_WIN32(error);
    }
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

static UINT resolve_verb(ShellContextMenu *menu, LPCMINVOKECOMMANDINFO info)
{
    BOOL has_wide = (info->fMask & CMIC_MASK_UNICODE) &&
                    info->cbSize >= sizeof(CMINVOKECOMMANDINFOEX);
    ULONG_PTR raw = (ULONG_PTR)info->lpVerb;
    /* MAKEINTRESOURCE(0) is NULL; it is still the first command offset. */
    if (!info->lpVerb && !has_wide) return 0;
    if (info->lpVerb && !(raw >> 16)) return (UINT)raw;
    if (has_wide) {
        LPCWSTR verb = ((LPCMINVOKECOMMANDINFOEX)info)->lpVerbW;
        ULONG_PTR raw_wide = (ULONG_PTR)verb;
        if (verb && !(raw_wide >> 16)) return (UINT)raw_wide;
        if (menu->background) {
            if (menu->background_can_create && wide_equal(verb, L"newfolder")) return 0;
            if (wide_equal(verb, L"refresh")) return menu->background_can_create ? 1 : 0;
        }
        if (wide_equal(verb, L"open")) return menu->item_count == 1 ? 0 : UINT_MAX;
        if (wide_equal(verb, L"copy")) return menu->item_count == 1 ? 1 : 0;
        if (wide_equal(verb, L"delete"))
            return menu->allow_destructive ? (menu->item_count == 1 ? 2 : 1) : UINT_MAX;
        if (wide_equal(verb, L"rename"))
            return menu->allow_destructive && menu->item_count == 1 ? 3 : UINT_MAX;
    }
    if (menu->background) {
        if (menu->background_can_create && ascii_equal(info->lpVerb, "newfolder")) return 0;
        if (ascii_equal(info->lpVerb, "refresh")) return menu->background_can_create ? 1 : 0;
    }
    if (ascii_equal(info->lpVerb, "open")) return menu->item_count == 1 ? 0 : UINT_MAX;
    if (ascii_equal(info->lpVerb, "copy")) return menu->item_count == 1 ? 1 : 0;
    if (ascii_equal(info->lpVerb, "delete"))
        return menu->allow_destructive ? (menu->item_count == 1 ? 2 : 1) : UINT_MAX;
    if (ascii_equal(info->lpVerb, "rename"))
        return menu->allow_destructive && menu->item_count == 1 ? 3 : UINT_MAX;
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

typedef struct RenamePromptState {
    WCHAR name[MAX_PATH];
    BOOL accepted;
} RenamePromptState;

static BYTE *dialog_align(BYTE *p)
{
    return (BYTE *)(((ULONG_PTR)p + 3u) & ~(ULONG_PTR)3u);
}

static BYTE *dialog_word(BYTE *p, WORD value)
{
    *(WORD *)p = value;
    return p + sizeof(WORD);
}

static BYTE *dialog_text(BYTE *p, LPCWSTR text)
{
    while (*text) p = dialog_word(p, (WORD)*text++);
    return dialog_word(p, 0);
}

static BYTE *dialog_item(BYTE *p, DWORD style, short x, short y, short cx, short cy,
                         WORD id, WORD class_atom, LPCWSTR title)
{
    p = dialog_align(p);
    DLGITEMTEMPLATE item = { style, 0, x, y, cx, cy, id };
    *(DLGITEMTEMPLATE *)p = item;
    p += sizeof(item);
    p = dialog_word(p, 0xffff);
    p = dialog_word(p, class_atom);
    p = dialog_text(p, title);
    return dialog_word(p, 0); /* no creation data */
}

static INT_PTR CALLBACK rename_prompt_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    RenamePromptState *state = (RenamePromptState *)GetWindowLongPtrW(hwnd, DWLP_USER);
    if (message == WM_INITDIALOG) {
        state = (RenamePromptState *)lp;
        SetWindowLongPtrW(hwnd, DWLP_USER, (LONG_PTR)state);
        SetDlgItemTextW(hwnd, ID_RENAME_EDIT, state->name);
        HWND edit = GetDlgItem(hwnd, ID_RENAME_EDIT);
        if (edit) SendMessageW(edit, EM_SETSEL, 0, -1);
        return FALSE;
    }
    if (message == WM_COMMAND && state) {
        WORD command = LOWORD(wp);
        if (command == ID_RENAME_OK) {
            state->name[0] = 0;
            GetDlgItemTextW(hwnd, ID_RENAME_EDIT, state->name, MAX_PATH);
            if (state->name[0]) state->accepted = TRUE;
            EndDialog(hwnd, state->accepted ? IDOK : IDCANCEL);
            return TRUE;
        }
        if (command == ID_RENAME_CANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
    }
    return FALSE;
}

static BOOL prompt_rename(HWND owner, LPCWSTR current_name, WCHAR *new_name)
{
    union { DWORD align; BYTE bytes[2048]; } storage;
    BYTE *p = storage.bytes;
    DLGTEMPLATE header = {
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE | DS_MODALFRAME | DS_SETFONT,
        0, 4, 10, 10, 220, 72
    };
    *(DLGTEMPLATE *)p = header;
    p += sizeof(header);
    p = dialog_word(p, 0); /* no menu */
    p = dialog_word(p, 0); /* default dialog class */
    p = dialog_text(p, L"Rename");
    p = dialog_word(p, 9); /* font point size */
    p = dialog_text(p, L"Segoe UI");
    p = dialog_item(p, WS_CHILD | WS_VISIBLE, 8, 8, 204, 12, 1000, 0x82, L"New name:");
    p = dialog_item(p, WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                    8, 23, 204, 14, ID_RENAME_EDIT, 0x81, current_name);
    p = dialog_item(p, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                    102, 48, 52, 16, ID_RENAME_OK, 0x80, L"OK");
    p = dialog_item(p, WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                    160, 48, 52, 16, ID_RENAME_CANCEL, 0x80, L"Cancel");
    (void)p;
    RenamePromptState state = {0};
    lstrcpynW(state.name, current_name, MAX_PATH);
    INT_PTR result = DialogBoxIndirectParamW(NULL, (LPCDLGTEMPLATEW)storage.bytes,
                                              owner, rename_prompt_proc, (LPARAM)&state);
    if (result != IDOK || !state.accepted) return FALSE;
    lstrcpynW(new_name, state.name, MAX_PATH);
    return TRUE;
}

static void show_file_error(HWND owner, LPCWSTR operation, LPCWSTR path, DWORD error)
{
    WCHAR message[MAX_PATH + 128];
    wsprintfW(message, L"%ls could not complete for:\n%ls\n\nSystem error: %lu",
              operation, path, error);
    MessageBoxW(owner, message, L"File operation", MB_OK | MB_ICONERROR);
}

static WCHAR *file_operation_list(ShellContextMenu *menu)
{
    SIZE_T chars = 1;
    for (UINT i = 0; i < menu->item_count; ++i) {
        SIZE_T n = lstrlenW(menu->paths[i]);
        if (chars > SIZE_MAX - n - 1) return NULL;
        chars += n + 1;
    }
    if (chars > SIZE_MAX / sizeof(WCHAR)) return NULL;
    WCHAR *list = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, chars * sizeof(WCHAR));
    if (!list) return NULL;
    WCHAR *cursor = list;
    for (UINT i = 0; i < menu->item_count; ++i) {
        SIZE_T n = lstrlenW(menu->paths[i]);
        for (SIZE_T j = 0; j <= n; ++j) cursor[j] = menu->paths[i][j];
        cursor += n + 1;
    }
    return list;
}

static HRESULT invoke_delete(ShellContextMenu *menu, HWND owner, BOOL no_ui)
{
    WCHAR *from = file_operation_list(menu);
    if (!from) return E_OUTOFMEMORY_;
    SHFILEOPSTRUCTW op = { .hwnd = owner, .wFunc = FO_DELETE, .pFrom = from,
                           .fFlags = FOF_ALLOWUNDO | (no_ui ? FOF_NOERRORUI : 0) };
    int error = SHFileOperationW(&op);
    HeapFree(GetProcessHeap(), 0, from);
    if (op.fAnyOperationsAborted) return E_ABORT_;
    if (error) {
        if (!no_ui) show_file_error(owner, L"Delete", menu->paths[0], (DWORD)error);
        return HR_WIN32(error);
    }
    return S_OK;
}

static BOOL valid_leaf_name(LPCWSTR name)
{
    if (!name || !name[0] || !lstrcmpW(name, L".") || !lstrcmpW(name, L"..")) return FALSE;
    int length = lstrlenW(name);
    if (name[length - 1] == L'.' || name[length - 1] == L' ') return FALSE;
    for (int i = 0; i < length; ++i) {
        WCHAR c = name[i];
        if (c < 32 || c == L'\\' || c == L'/' || c == L':' || c == L'*' ||
            c == L'?' || c == L'"' || c == L'<' || c == L'>' || c == L'|') return FALSE;
    }
    return TRUE;
}

static HRESULT invoke_rename(ShellContextMenu *menu, HWND owner)
{
    WCHAR *path = menu->paths[0];
    int length = lstrlenW(path), leaf = 0;
    for (int i = 0; i < length; ++i)
        if (path[i] == L'\\' || path[i] == L'/') leaf = i + 1;
    WCHAR new_name[MAX_PATH], target[MAX_PATH];
    if (!prompt_rename(owner, path + leaf, new_name)) return E_ABORT_;
    if (!valid_leaf_name(new_name) || leaf + lstrlenW(new_name) >= MAX_PATH) {
        MessageBoxW(owner, L"Enter a valid name within the same folder.",
                    L"Rename", MB_OK | MB_ICONWARNING);
        return E_INVALIDARG_;
    }
    for (int i = 0; i < leaf; ++i) target[i] = path[i];
    lstrcpynW(target + leaf, new_name, MAX_PATH - leaf);
    WCHAR from[MAX_PATH + 1];
    lstrcpynW(from, path, MAX_PATH);
    from[length + 1] = 0;
    SHFILEOPSTRUCTW op = { .hwnd = owner, .wFunc = FO_RENAME, .pFrom = from,
                           .pTo = target };
    int error = SHFileOperationW(&op);
    if (op.fAnyOperationsAborted) return E_ABORT_;
    if (error) {
        show_file_error(owner, L"Rename", path, (DWORD)error);
        return HR_WIN32(error);
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE context_invoke(IContextMenu *iface, LPCMINVOKECOMMANDINFO info)
{
    ShellContextMenu *menu = (ShellContextMenu *)iface;
    if (!info) return E_POINTER_;
    if (info->cbSize < sizeof(CMINVOKECOMMANDINFO)) return E_INVALIDARG_;
    UINT verb = resolve_verb(menu, info);
    if (verb >= menu->command_count) return E_INVALIDARG_;
    if (menu->background) {
        UINT refresh_verb = menu->background_can_create ? 1u : 0u;
        if (verb == refresh_verb) return S_OK; /* Explorer refreshes the current view. */
        if (!menu->background_can_create) return E_INVALIDARG_;
        WCHAR path[MAX_PATH];
        lstrcpynW(path, menu->folder, MAX_PATH);
        SIZE_T length = lstrlenW(path);
        if (length && path[length - 1] != L'\\') {
            if (length + 1 >= MAX_PATH) return E_INVALIDARG_;
            path[length++] = L'\\'; path[length] = 0;
        }
        static const WCHAR base[] = L"New folder";
        for (UINT suffix = 0; suffix < 1000; ++suffix) {
            WCHAR leaf[48];
            if (!suffix) lstrcpynW(leaf, base, ARRAYSIZE(leaf));
            else wsprintfW(leaf, L"New folder (%u)", suffix + 1);
            if (length + lstrlenW(leaf) >= MAX_PATH) return E_INVALIDARG_;
            lstrcpynW(path + length, leaf, MAX_PATH - (int)length);
            if (CreateDirectoryW(path, NULL)) return S_OK;
            if (GetLastError() != ERROR_ALREADY_EXISTS) return HR_WIN32(GetLastError());
        }
        return E_FAIL_;
    }
    if (menu->item_count == 1) {
        if (verb == 1) return copy_paths_to_clipboard(menu, info->hwnd);
        if (verb == 2) return invoke_delete(menu, info->hwnd, (info->fMask & CMIC_MASK_FLAG_NO_UI) != 0);
        if (verb == 3) return invoke_rename(menu, info->hwnd);
    } else {
        if (verb == 0) return copy_paths_to_clipboard(menu, info->hwnd);
        if (verb == 1) return invoke_delete(menu, info->hwnd, (info->fMask & CMIC_MASK_FLAG_NO_UI) != 0);
    }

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
    /* The validation variants do not return a string. Their result reports
       whether the relative command offset is currently present. */
    if (type == GCS_VALIDATEA || type == GCS_VALIDATEW)
        return id < menu->command_count ? S_OK : S_FALSE;
    if (!output) return E_POINTER_;
    if (capacity == 0) return E_INVALIDARG_;
    if (id >= menu->command_count) return E_INVALIDARG_;
    if (menu->background) {
        static const LPCSTR verbs_a[] = {"newfolder", "refresh"};
        static const LPCWSTR verbs_w[] = {L"newfolder", L"refresh"};
        static const LPCSTR help_a[] = {"Create a folder in this location", "Refresh this location"};
        static const LPCWSTR help_w[] = {L"Create a folder in this location", L"Refresh this location"};
        UINT verb = menu->background_can_create ? (UINT)id : 1u;
        switch (type) {
        case GCS_VERBA: lstrcpynA(output, verbs_a[verb], capacity); return S_OK;
        case GCS_VERBW: lstrcpynW((LPWSTR)output, verbs_w[verb], capacity); return S_OK;
        case GCS_HELPTEXTA: lstrcpynA(output, help_a[verb], capacity); return S_OK;
        case GCS_HELPTEXTW: lstrcpynW((LPWSTR)output, help_w[verb], capacity); return S_OK;
        default: output[0] = 0; return E_NOTIMPL_;
        }
    }
    static const LPCSTR single_verbs_a[] = {"open", "copy", "delete", "rename"};
    static const LPCWSTR single_verbs_w[] = {L"open", L"copy", L"delete", L"rename"};
    static const LPCSTR single_help_a[] = {"Open the selected item", "Copy the selected path(s)",
                                           "Delete the selected item", "Rename the selected item"};
    static const LPCWSTR single_help_w[] = {L"Open the selected item", L"Copy the selected path(s)",
                                            L"Delete the selected item", L"Rename the selected item"};
    static const LPCSTR multi_verbs_a[] = {"copy", "delete"};
    static const LPCWSTR multi_verbs_w[] = {L"copy", L"delete"};
    static const LPCSTR multi_help_a[] = {"Copy the selected path(s)", "Delete the selected items"};
    static const LPCWSTR multi_help_w[] = {L"Copy the selected path(s)", L"Delete the selected items"};
    LPCSTR verb_a = menu->item_count == 1 ? single_verbs_a[id] : multi_verbs_a[id];
    LPCWSTR verb_w = menu->item_count == 1 ? single_verbs_w[id] : multi_verbs_w[id];
    LPCSTR help_a = menu->item_count == 1 ? single_help_a[id] : multi_help_a[id];
    LPCWSTR help_w = menu->item_count == 1 ? single_help_w[id] : multi_help_w[id];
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
    menu->allow_destructive = TRUE;
    for (UINT i = 0; i < count; ++i) {
        if (!paths[i] || !paths[i][0] || lstrlenW(paths[i]) >= MAX_PATH) {
            HeapFree(GetProcessHeap(), 0, menu);
            return E_INVALIDARG_;
        }
        lstrcpynW(menu->paths[i], paths[i], MAX_PATH);
        if (lstrlenW(paths[i]) == 3 && paths[i][1] == L':' && paths[i][2] == L'\\')
            menu->allow_destructive = FALSE;
    }
    *out = &menu->iface;
    return S_OK;
}

HRESULT shell_context_background_create(LPCWSTR folder, REFIID iid, void **out)
{
    if (!out) return E_POINTER_;
    *out = NULL;
    if (!folder || lstrlenW(folder) >= MAX_PATH || !iid) return E_INVALIDARG_;
    if (!same_guid(iid, &IID_IContextMenu) && !same_guid(iid, &IID_IUnknown_))
        return E_NOINTERFACE_;
    ShellContextMenu *menu = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*menu));
    if (!menu) return E_OUTOFMEMORY_;
    menu->iface.lpVtbl = &context_vtbl;
    menu->refs = 1;
    menu->background = TRUE;
    menu->background_can_create = folder[0] != 0;
    lstrcpynW(menu->folder, folder, MAX_PATH);
    *out = &menu->iface;
    return S_OK;
}

