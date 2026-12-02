/* dlltest.exe — DllMain, exported calls, static TLS, LoadLibrary,
 * GetModuleFileName with more than 64 modules loaded, exports found by
 * ordinal alone, system DLL calls Delphi programs and LibreOffice
 * make at start, and the system's delay-load helper */
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>
#include <objbase.h>
#include <mfobjects.h>
#include <propkeydef.h>
#include <propsys.h>
#include <propkey.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shobjidl.h>
#include "../shell32/recycle_namespace.h"

/* Statically imported from testdll.dll */
__declspec(dllimport) int testdll_add(int a, int b);
__declspec(dllimport) int testdll_get_tls(void);
__declspec(dllimport) void testdll_set_tls(int v);
__declspec(dllimport) long testdll_process_attach(void);
__declspec(dllimport) long testdll_thread_attach(void);

static int pass, fail;
#define CHECK(c) do{ if(c) pass++; else { fail++; printf("FAIL line %d: %s\n",__LINE__,#c);} }while(0)

static void shell_file_type_name(void)
{
    SHFILEINFOW info = {0};
    DWORD_PTR result = SHGetFileInfoW(L"C:\\nonexistent\\probe.txt", FILE_ATTRIBUTE_NORMAL,
        &info, sizeof(info), SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES);
    CHECK(result != 0);
    CHECK(!lstrcmpW(info.szTypeName, L"Text Document"));
}

static HGLOBAL make_shell_test_drop(const void *payload, SIZE_T payload_size, DWORD offset)
{
    SIZE_T size = sizeof(DROPFILES) + payload_size;
    HGLOBAL drop = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size);
    DROPFILES *header = drop ? GlobalLock(drop) : NULL;
    if (!header) { if (drop) GlobalFree(drop); return NULL; }
    header->pFiles = offset ? offset : sizeof(*header);
    header->fWide = TRUE;
    if (header->pFiles <= size && payload_size <= size - header->pFiles)
        CopyMemory((BYTE *)header + header->pFiles, payload, payload_size);
    GlobalUnlock(drop);
    return drop;
}

static void shell_drag_query_file_contract(void)
{
    WCHAR path[402];
    for (UINT i = 0; i < 400; ++i) path[i] = L'a' + (i % 26);
    path[400] = path[401] = 0;
    HGLOBAL drop = make_shell_test_drop(path, sizeof(path), 0);
    CHECK(drop != NULL);
    if (drop) {
        WCHAR wide[402];
        char ansi[402], short_ansi[12];
        CHECK(DragQueryFileW(drop, 0, NULL, 0) == 400 &&
              DragQueryFileW(drop, (UINT)-1, NULL, 0) == 1 &&
              DragQueryFileW(drop, 0, wide, ARRAYSIZE(wide)) == 400 &&
              !lstrcmpW(wide, path));
        CHECK(DragQueryFileA(drop, 0, NULL, 0) == 400 &&
              DragQueryFileA(drop, 0, ansi, ARRAYSIZE(ansi)) == 400 &&
              strlen(ansi) == 400 &&
              DragQueryFileA(drop, 0, short_ansi, ARRAYSIZE(short_ansi)) == 11 &&
              short_ansi[11] == 0);
        DragFinish(drop);
    }

    WCHAR unterminated[] = {L'x', 0};
    drop = make_shell_test_drop(unterminated, sizeof(unterminated), 0);
    CHECK(drop != NULL);
    if (drop) {
        WCHAR out[8] = {L'X'};
        CHECK(DragQueryFileW(drop, (UINT)-1, NULL, 0) == 0 &&
              DragQueryFileW(drop, 0, out, ARRAYSIZE(out)) == 0 && out[0] == L'X');
        DragFinish(drop);
    }

    drop = make_shell_test_drop(path, sizeof(path), sizeof(DROPFILES) + sizeof(path) + 1);
    CHECK(drop != NULL);
    if (drop) {
        CHECK(DragQueryFileW(drop, (UINT)-1, NULL, 0) == 0 &&
              DragQueryFileW(drop, 0, NULL, 0) == 0);
        DragFinish(drop);
    }
}

static void shell_file_info_a_short_size(void)
{
    struct {
        SHFILEINFOA info;
        BYTE guard[16];
    } storage;
    memset(&storage, 0xA5, sizeof(storage));
    DWORD_PTR result = SHGetFileInfoA("C:\\nonexistent\\probe.txt", FILE_ATTRIBUTE_NORMAL,
        &storage.info, sizeof(HICON), SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES);
    CHECK(result != 0);
    const BYTE *bytes = (const BYTE *)&storage;
    for (SIZE_T i = sizeof(HICON); i < sizeof(storage); ++i)
        CHECK(bytes[i] == 0xA5);
}

static void common_dialog_public_abi(void)
{
    HMODULE module = LoadLibraryW(L"comdlg32.dll");
    CHECK(module != NULL);
    if (!module) return;
    typedef BOOL (WINAPI *GetOpenFileNameWProc)(LPOPENFILENAMEW);
    typedef DWORD (WINAPI *CommDlgExtendedErrorProc)(void);
    GetOpenFileNameWProc open_dialog = (GetOpenFileNameWProc)GetProcAddress(module, "GetOpenFileNameW");
    CommDlgExtendedErrorProc extended_error =
        (CommDlgExtendedErrorProc)GetProcAddress(module, "CommDlgExtendedError");
    CHECK(open_dialog != NULL);
    CHECK(extended_error != NULL);
    if (open_dialog && extended_error) {
        OPENFILENAMEW input = {0};
        WCHAR output[MAX_PATH] = {0};
        input.lStructSize = 1; /* Reject before reading fields beyond the legacy ABI prefix. */
        input.lpstrFile = output;
        input.nMaxFile = ARRAYSIZE(output);
        CHECK(!open_dialog(&input));
        CHECK(extended_error() == CDERR_STRUCTSIZE);
    }
    FreeLibrary(module);
}

static volatile int tls_ok;
static DWORD WINAPI tworker(LPVOID a)
{
    (void)a;
    int before = testdll_get_tls();      /* fresh per-thread copy: initializer value */
    testdll_set_tls(0x1234);
    Sleep(2);
    if (before == 0xABCD && testdll_get_tls() == 0x1234) InterlockedIncrement((LONG*)&tls_ok);
    return 0;
}

/* Exports Windows has by ordinal alone: uxtheme's dark mode (WinSCP and
 * Notepad++ call ordinal 135, SetPreferredAppMode, with one argument; an
 * ordinal Windows leaves empty, such as 134, is NULL, not another export) */
static void ordinals(void)
{
    HMODULE ux = LoadLibraryA("uxtheme.dll");
    CHECK(ux != NULL);
    typedef int (WINAPI *ModeFn)(int);
    typedef BOOL (WINAPI *WndFn)(HWND, BOOL);
    ModeFn mode = (ModeFn)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    WndFn allow = (WndFn)GetProcAddress(ux, MAKEINTRESOURCEA(133));
    CHECK(mode && mode(1) == 0 && mode(0) == 1);
    CHECK(allow && !allow(NULL, TRUE));
    CHECK(GetProcAddress(ux, MAKEINTRESOURCEA(104)) != NULL);
    CHECK(GetProcAddress(ux, MAKEINTRESOURCEA(134)) == NULL);
}

/* An image list written to a stream and read back (Delphi keeps its forms'
 * image lists this way): five 16x16 images, four to a row in the stream's
 * bitmap, the fifth drawn from the second row */
static void imagelist_stream(void)
{
    static const COLORREF colors[5] = { RGB(255, 0, 0), RGB(0, 255, 0), RGB(0, 0, 255), RGB(255, 255, 255), RGB(200, 100, 50) };
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), 80, -16, 1, 32, BI_RGB, 0, 0, 0, 0, 0 } };
    DWORD *px = NULL;
    HBITMAP bm = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    CHECK(bm && px);
    if (!bm || !px) return;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 80; x++) {
            COLORREF c = colors[x / 16];
            px[y * 80 + x] = (DWORD)GetRValue(c) << 16 | (DWORD)GetGValue(c) << 8 | GetBValue(c);
        }
    HIMAGELIST il = ImageList_Create(16, 16, ILC_COLOR24 | ILC_MASK, 5, 2);
    CHECK(il && ImageList_Add(il, bm, NULL) == 0 && ImageList_GetImageCount(il) == 5);
    IStream *s = NULL;
    CHECK(CreateStreamOnHGlobal(NULL, TRUE, &s) == S_OK && s);
    if (!il || !s) return;
    CHECK(ImageList_Write(il, s));
    LARGE_INTEGER zero = { 0 };
    char magic[2] = { 0 };
    ULONG got = 0;
    IStream_Seek(s, zero, STREAM_SEEK_SET, NULL);
    CHECK(s->lpVtbl->Read(s, magic, 2, &got) == S_OK && got == 2 && magic[0] == 'I' && magic[1] == 'L');
    IStream_Seek(s, zero, STREAM_SEEK_SET, NULL);
    HIMAGELIST back = ImageList_Read(s);
    int cx = 0, cy = 0;
    CHECK(back && ImageList_GetImageCount(back) == 5 && ImageList_GetIconSize(back, &cx, &cy) && cx == 16 && cy == 16);
    HDC dc = CreateCompatibleDC(NULL);
    BITMAPINFO tbi = { { sizeof(BITMAPINFOHEADER), 16, -16, 1, 32, BI_RGB, 0, 0, 0, 0, 0 } };
    DWORD *tp = NULL;
    HBITMAP target = CreateDIBSection(NULL, &tbi, DIB_RGB_COLORS, (void **)&tp, NULL, 0);
    HGDIOBJ old = SelectObject(dc, target);
    CHECK(back && ImageList_Draw(back, 4, dc, 0, 0, ILD_NORMAL));
    GdiFlush();
    CHECK(tp && (tp[8 * 16 + 8] & 0xFFFFFF) == 0xC86432);       /* RGB(200, 100, 50) */
    SelectObject(dc, old);
    DeleteObject(target);
    DeleteDC(dc);
    if (back) ImageList_Destroy(back);
    ImageList_Destroy(il);
    IStream_Release(s);
    DeleteObject(bm);
}

/* The shell namespace: the desktop folder parses a path, names it, binds
 * to it and lists it (WinSCP's drive tree starts from SHGetDesktopFolder);
 * called through the vtables, as programs see IShellFolder and IEnumIDList */
typedef HRESULT (WINAPI *DeskFn)(void **);
typedef HRESULT (WINAPI *ParseFn)(void *, HWND, void *, LPWSTR, ULONG *, void **, ULONG *);
typedef HRESULT (WINAPI *EnumFn)(void *, HWND, DWORD, void **);
typedef HRESULT (WINAPI *BindFn)(void *, const void *, void *, REFIID, void **);
typedef HRESULT (WINAPI *NameFn)(void *, const void *, DWORD, void *);
typedef HRESULT (WINAPI *NextFn)(void *, ULONG, void **, ULONG *);
typedef HRESULT (WINAPI *SkipFn)(void *, ULONG);
typedef HRESULT (WINAPI *ResetFn)(void *);
typedef HRESULT (WINAPI *CloneFn)(void *, void **);
typedef BOOL (WINAPI *PathFn)(const void *, LPWSTR);
typedef ULONG (WINAPI *RelFn)(void *);
#define VT(o, i) ((*(void ***)(o))[i])
static void shell_folders(void)
{
    static const GUID iid_folder = { 0x000214E6, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    DeskFn desk = (DeskFn)GetProcAddress(LoadLibraryA("shell32.dll"), "SHGetDesktopFolder");
    void *top = NULL, *pidl = NULL, *win = NULL, *en = NULL;
    CHECK(desk && desk(&top) == S_OK && top);
    if (!top) return;
    ULONG eaten = 0, attrs = 0x20000000;                    /* SFGAO_FOLDER */
    WCHAR name[] = L"C:\\Windows";
    CHECK(((ParseFn)VT(top, 3))(top, NULL, NULL, name, &eaten, &pidl, &attrs) == S_OK && pidl && attrs == 0x20000000);
    struct { UINT type; union { LPWSTR w; char c[MAX_PATH]; }; } sr = { 0 };
    CHECK(pidl && ((NameFn)VT(top, 11))(top, pidl, 1 /* SHGDN_INFOLDER */, &sr) == S_OK && sr.type == 0 && !lstrcmpiW(sr.w, L"Windows"));
    if (sr.type == 0 && sr.w) CoTaskMemFree(sr.w);
    CHECK(pidl && ((BindFn)VT(top, 5))(top, pidl, NULL, &iid_folder, &win) == S_OK && win);
    BOOL system32 = FALSE;
    if (win && ((EnumFn)VT(win, 4))(win, NULL, 0x20 | 0x40, &en) == S_OK && en) {
        /* IEnumIDList::Clone starts at the same cursor as its source. */
        void *copy = NULL, *first = NULL, *copied_first = NULL;
        ULONG first_got = 0, copied_got = 0;
        PathFn path_from_id = (PathFn)GetProcAddress(LoadLibraryA("shell32.dll"), "SHGetPathFromIDListW");
        CHECK(((CloneFn)VT(en, 6))(en, &copy) == S_OK && copy);
        CHECK(copy && ((NextFn)VT(en, 3))(en, 1, &first, &first_got) == S_OK && first_got == 1);
        CHECK(copy && ((NextFn)VT(copy, 3))(copy, 1, &copied_first, &copied_got) == S_OK && copied_got == 1);
        WCHAR first_path[MAX_PATH], copied_path[MAX_PATH];
        CHECK(first && copied_first && path_from_id && path_from_id(first, first_path) &&
              path_from_id(copied_first, copied_path) && !lstrcmpiW(first_path, copied_path));
        if (first) CoTaskMemFree(first);
        if (copied_first) CoTaskMemFree(copied_first);
        if (copy) ((RelFn)VT(copy, 2))(copy);
        CHECK(((ResetFn)VT(en, 5))(en) == S_OK);

        /* Next(0) succeeds, and Skip distinguishes exact exhaustion from a short skip. */
        void *probe = NULL;
        CHECK(((EnumFn)VT(win, 4))(win, NULL, 0x20 | 0x40, &probe) == S_OK && probe);
        ULONG item_count = 0;
        if (probe) {
            void *item = NULL;
            ULONG got = 0;
            ULONG zero_got = 99;
            CHECK(((NextFn)VT(probe, 3))(probe, 0, NULL, &zero_got) == S_OK && zero_got == 0);
            while (((NextFn)VT(probe, 3))(probe, 1, &item, &got) == S_OK && got == 1) {
                ++item_count;
                CoTaskMemFree(item);
            }
            CHECK(item_count > 0);
            CHECK(((ResetFn)VT(probe, 5))(probe) == S_OK);
            CHECK(((SkipFn)VT(probe, 4))(probe, 0xFFFFFFFFu) == S_FALSE);
            CHECK(((ResetFn)VT(probe, 5))(probe) == S_OK);
            CHECK(((SkipFn)VT(probe, 4))(probe, item_count) == S_OK);
            item = NULL; got = 99;
            CHECK(((NextFn)VT(probe, 3))(probe, 1, &item, &got) == S_FALSE && got == 0);
            CHECK(((SkipFn)VT(probe, 4))(probe, 1) == S_FALSE);
            ((RelFn)VT(probe, 2))(probe);
        }
        void *item;
        ULONG got;
        while (((NextFn)VT(en, 3))(en, 1, &item, &got) == S_OK && got == 1) {
            if (((NameFn)VT(win, 11))(win, item, 1, &sr) == S_OK && sr.type == 0) {
                system32 |= !lstrcmpiW(sr.w, L"System32");
                CoTaskMemFree(sr.w);
            }
            CoTaskMemFree(item);
        }
        ((RelFn)VT(en, 2))(en);
    }
    CHECK(system32);
    if (win) ((RelFn)VT(win, 2))(win);
    CoTaskMemFree(pidl);
    ((RelFn)VT(top, 2))(top);
}

static BOOL write_shell_test_file(const WCHAR *path, const char *text)
{
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    DWORD written = 0, length = (DWORD)strlen(text);
    BOOL ok = WriteFile(file, text, length, &written, NULL) && written == length;
    CloseHandle(file);
    return ok;
}

static BOOL shell_test_file_matches(const WCHAR *path, const char *expected)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    char actual[64] = {0};
    DWORD read = 0;
    BOOL ok = ReadFile(file, actual, sizeof(actual) - 1, &read, NULL) &&
              read == strlen(expected) && !memcmp(actual, expected, read);
    CloseHandle(file);
    return ok;
}

static BOOL shell_link_contains_path(const WCHAR *shortcut, LPCWSTR target)
{
    HANDLE file = CreateFileW(shortcut, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    DWORD size = GetFileSize(file, NULL), read = 0;
    BYTE bytes[8192];
    BOOL ok = size != INVALID_FILE_SIZE && size <= sizeof(bytes) &&
              ReadFile(file, bytes, size, &read, NULL) && read == size;
    CloseHandle(file);
    if (!ok) return FALSE;
    const BYTE *needle = (const BYTE *)target;
    SIZE_T length = (wcslen(target) + 1) * sizeof(WCHAR);
    for (SIZE_T i = 0; i + length <= size; ++i)
        if (!memcmp(bytes + i, needle, length)) return TRUE;
    return FALSE;
}

/* IContextMenu returns canonical verbs, copies a real selection as CF_HDROP,
   and deletes only this disposable fixture through its no-UI verb path. */
static void shell_context_menu_actions(void)
{
    typedef HRESULT (WINAPI *GetDesktopFolderFn)(void **);
    typedef HRESULT (WINAPI *BindToParentFn)(const void *, REFIID, void **, const void **);
    typedef HRESULT (WINAPI *ParseNameFn)(void *, HWND, void *, LPWSTR, ULONG *, void **, ULONG *);
    typedef HRESULT (WINAPI *GetUIObjectOfFn)(void *, HWND, UINT, const void **, REFIID,
                                               UINT *, void **);
    typedef HRESULT (WINAPI *CreateViewObjectFn)(void *, HWND, REFIID, void **);
    typedef HRESULT (WINAPI *BindToObjectFn)(void *, const void *, void *, REFIID, void **);
    typedef ULONG (WINAPI *ReleaseFn)(void *);
    HMODULE shell = LoadLibraryW(L"shell32.dll");
    CHECK(shell != NULL);
    if (!shell) return;
    GetDesktopFolderFn get_desktop = (GetDesktopFolderFn)GetProcAddress(shell, "SHGetDesktopFolder");
    BindToParentFn bind_parent = (BindToParentFn)GetProcAddress(shell, "SHBindToParent");
    CHECK(get_desktop && bind_parent);
    if (!get_desktop || !bind_parent) { FreeLibrary(shell); return; }

    const WCHAR tests[] = L"C:\\Tests";
    BOOL tests_created = CreateDirectoryW(tests, NULL);
    CHECK(tests_created || GetLastError() == ERROR_ALREADY_EXISTS);
    WCHAR path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%ls\\ContextMenu-%lu-%lu.txt", tests,
             GetCurrentProcessId(), GetTickCount());
    BOOL created = write_shell_test_file(path, "context menu fixture");
    CHECK(created);
    if (!created) goto cleanup;

    static const GUID iid_folder = {0x000214e6, 0x0000, 0x0000,
                                    {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    void *desktop = NULL, *pidl = NULL, *parent = NULL, *context = NULL;
    const void *last = NULL;
    ULONG eaten = 0, attributes = 0xffffffffu;
    WCHAR display_path[MAX_PATH];
    lstrcpynW(display_path, path, MAX_PATH);
    CHECK(get_desktop(&desktop) == S_OK && desktop);
    if (!desktop) goto release_objects;
    CHECK(((ParseNameFn)VT(desktop, 3))(desktop, NULL, NULL, display_path,
          &eaten, &pidl, &attributes) == S_OK && pidl);
    if (!pidl) goto release_objects;
    CHECK(bind_parent(pidl, &iid_folder, &parent, &last) == S_OK && parent && last);
    if (!parent || !last) goto release_objects;

    static const GUID iid_context_menu = {0x000214e4, 0x0000, 0x0000,
                                          {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    void *root_context = NULL;
    CHECK(((CreateViewObjectFn)VT(desktop, 8))(desktop, NULL, &iid_context_menu,
                                               &root_context) == S_OK && root_context);
    if (root_context) {
        HMENU root_popup = CreatePopupMenu();
        CHECK(root_popup != NULL);
        if (root_popup) {
            HRESULT root_count = ((HRESULT (WINAPI *)(void *, HMENU, UINT, UINT,
                UINT, UINT))VT(root_context, 3))(root_context, root_popup, 0, 1, 2, CMF_NORMAL);
            WCHAR root_label[32] = L"";
            CHECK(root_count == 1 && GetMenuItemCount(root_popup) == 1);
            CHECK(GetMenuStringW(root_popup, 0, root_label, ARRAYSIZE(root_label),
                MF_BYPOSITION) > 0 && !lstrcmpW(root_label, L"Refresh"));
            CMINVOKECOMMANDINFO root_invoke = {.cbSize = sizeof(root_invoke)};
            CHECK(((HRESULT (WINAPI *)(void *, LPCMINVOKECOMMANDINFO))VT(root_context, 4))
                (root_context, &root_invoke) == S_OK);
            DestroyMenu(root_popup);
        }
        ((ULONG (WINAPI *)(void *))VT(root_context, 2))(root_context);
    }
    /* CreateViewObject exposes a distinct context menu for empty folder space. */
    WCHAR background_path[MAX_PATH];
    swprintf(background_path, MAX_PATH, L"%ls\\Background-%lu-%lu", tests,
             GetCurrentProcessId(), GetTickCount());
    BOOL background_created = CreateDirectoryW(background_path, NULL);
    CHECK(background_created);
    if (background_created) {
        WCHAR parse_background[MAX_PATH];
        lstrcpynW(parse_background, background_path, MAX_PATH);
        void *background_pidl = NULL, *background_folder = NULL, *background_menu = NULL;
        CHECK(((ParseNameFn)VT(desktop, 3))(desktop, NULL, NULL, parse_background,
              &eaten, &background_pidl, &attributes) == S_OK && background_pidl);
        if (background_pidl &&
            ((BindToObjectFn)VT(desktop, 5))(desktop, background_pidl, NULL,
                &iid_folder, &background_folder) == S_OK && background_folder) {
            CHECK(((CreateViewObjectFn)VT(background_folder, 8))(background_folder, NULL,
                &iid_context_menu, &background_menu) == S_OK && background_menu);
            if (background_menu) {
                HMENU background_popup = CreatePopupMenu();
                CHECK(background_popup != NULL);
                if (background_popup) {
                    HRESULT menu_count = ((HRESULT (WINAPI *)(void *, HMENU, UINT, UINT,
                        UINT, UINT))VT(background_menu, 3))(background_menu, background_popup,
                                                            0, 1, 4, CMF_NORMAL);
                    CHECK(menu_count == 2 && GetMenuItemCount(background_popup) == 2);
                    WCHAR first_background[32] = L"", second_background[32] = L"";
                    CHECK(GetMenuStringW(background_popup, 0, first_background,
                        ARRAYSIZE(first_background), MF_BYPOSITION) > 0 &&
                        !lstrcmpW(first_background, L"New folder"));
                    CHECK(GetMenuStringW(background_popup, 1, second_background,
                        ARRAYSIZE(second_background), MF_BYPOSITION) > 0 &&
                        !lstrcmpW(second_background, L"Refresh"));
                    CMINVOKECOMMANDINFO background_invoke = {.cbSize = sizeof(background_invoke)};
                    CHECK(((HRESULT (WINAPI *)(void *, LPCMINVOKECOMMANDINFO))VT(background_menu, 4))
                        (background_menu, &background_invoke) == S_OK);
                    WCHAR new_folder[MAX_PATH];
                    swprintf(new_folder, MAX_PATH, L"%ls\\New folder", background_path);
                    DWORD new_folder_attrs = GetFileAttributesW(new_folder);
                    CHECK(new_folder_attrs != INVALID_FILE_ATTRIBUTES &&
                          (new_folder_attrs & FILE_ATTRIBUTE_DIRECTORY));
                    if (new_folder_attrs != INVALID_FILE_ATTRIBUTES) RemoveDirectoryW(new_folder);
                    DestroyMenu(background_popup);
                }
                ((ULONG (WINAPI *)(void *))VT(background_menu, 2))(background_menu);
            }
            ((ULONG (WINAPI *)(void *))VT(background_folder, 2))(background_folder);
        }
        if (background_pidl) CoTaskMemFree(background_pidl);
        RemoveDirectoryW(background_path);
    }
    const void *selection[] = {last};
    CHECK(((GetUIObjectOfFn)VT(parent, 10))(parent, NULL, 1, selection,
          &iid_context_menu, NULL, &context) == S_OK && context);
    if (!context) goto release_objects;
    HMENU menu = CreatePopupMenu();
    CHECK(menu != NULL);
    if (menu) {
        HRESULT count = ((HRESULT (WINAPI *)(void *, HMENU, UINT, UINT, UINT, UINT))VT(context, 3))
            (context, menu, 0, 40, 43, CMF_NORMAL);
        CHECK(count == 4 && GetMenuItemCount(menu) == 4);
        WCHAR first[32] = L"", second[32] = L"", third[32] = L"", fourth[32] = L"";
        CHECK(GetMenuStringW(menu, 0, first, ARRAYSIZE(first), MF_BYPOSITION) > 0 &&
              !lstrcmpW(first, L"Open"));
        CHECK(GetMenuStringW(menu, 1, second, ARRAYSIZE(second), MF_BYPOSITION) > 0 &&
              !lstrcmpW(second, L"Copy"));
        CHECK(GetMenuStringW(menu, 2, third, ARRAYSIZE(third), MF_BYPOSITION) > 0 &&
              !lstrcmpW(third, L"Delete"));
        CHECK(GetMenuStringW(menu, 3, fourth, ARRAYSIZE(fourth), MF_BYPOSITION) > 0 &&
              !lstrcmpW(fourth, L"Rename"));
        char verb[16] = {0};
        CHECK(((HRESULT (WINAPI *)(void *, UINT_PTR, UINT, UINT *, LPSTR, UINT))VT(context, 5))
            (context, 1, GCS_VERBA, NULL, verb, sizeof(verb)) == S_OK && !strcmp(verb, "copy"));
        lstrcpynA(verb, "", sizeof(verb));
        CHECK(((HRESULT (WINAPI *)(void *, UINT_PTR, UINT, UINT *, LPSTR, UINT))VT(context, 5))
            (context, 2, GCS_VERBA, NULL, verb, sizeof(verb)) == S_OK && !strcmp(verb, "delete"));
        HRESULT (WINAPI *get_command_string)(void *, UINT_PTR, UINT, UINT *, LPSTR, UINT) =
            (HRESULT (WINAPI *)(void *, UINT_PTR, UINT, UINT *, LPSTR, UINT))VT(context, 5);
        CHECK(get_command_string(context, 0, GCS_VALIDATEA, NULL, NULL, 0) == S_OK);
        CHECK(get_command_string(context, 3, GCS_VALIDATEW, NULL, NULL, 0) == S_OK);
        CHECK(get_command_string(context, 4, GCS_VALIDATEA, NULL, NULL, 0) == S_FALSE);
        CHECK(get_command_string(context, 4, GCS_VERBA, NULL, verb, sizeof(verb)) == E_INVALIDARG);
        CMINVOKECOMMANDINFO invoke = {.cbSize = sizeof(invoke), .lpVerb = MAKEINTRESOURCEA(1)};
        CHECK(((HRESULT (WINAPI *)(void *, LPCMINVOKECOMMANDINFO))VT(context, 4))
            (context, &invoke) == S_OK);
        CHECK(OpenClipboard(NULL));
        HDROP drop = (HDROP)GetClipboardData(CF_HDROP);
        WCHAR copied[MAX_PATH] = L"";
        CHECK(drop && DragQueryFileW(drop, 0, copied, ARRAYSIZE(copied)) != 0 &&
              !lstrcmpiW(copied, path) && DragQueryFileW(drop, (UINT)-1, NULL, 0) == 1);
        CloseClipboard();
        invoke.fMask = CMIC_MASK_FLAG_NO_UI;
        invoke.lpVerb = MAKEINTRESOURCEA(2);
        CHECK(((HRESULT (WINAPI *)(void *, LPCMINVOKECOMMANDINFO))VT(context, 4))
            (context, &invoke) == S_OK);
        CHECK(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES);
        DestroyMenu(menu);
    }

release_objects:
    if (context) ((ReleaseFn)VT(context, 2))(context);
    if (parent) ((ReleaseFn)VT(parent, 2))(parent);
    if (desktop) ((ReleaseFn)VT(desktop, 2))(desktop);
    if (pidl) CoTaskMemFree(pidl);
cleanup:
    if (created) DeleteFileW(path);
    if (tests_created) RemoveDirectoryW(tests);
    FreeLibrary(shell);
}

static void shell_recent_docs_path_formats(void)
{
    const WCHAR tests[] = L"C:\\Tests";
    BOOL tests_created = CreateDirectoryW(tests, NULL);
    if (!tests_created && GetLastError() != ERROR_ALREADY_EXISTS) {
        CHECK(FALSE);
        return;
    }
    WCHAR target[MAX_PATH], recent[MAX_PATH] = {0}, pattern[MAX_PATH], found[MAX_PATH] = {0};
    swprintf(target, MAX_PATH, L"%ls\\Recent-%lu-%lu.txt", tests,
             GetCurrentProcessId(), GetTickCount());
    BOOL created = write_shell_test_file(target, "recent document fixture");
    CHECK(created);
    if (!created) goto cleanup;
    CHECK(SHGetFolderPathW(NULL, CSIDL_RECENT | CSIDL_FLAG_CREATE, NULL, 0, recent) == S_OK);
    if (!recent[0]) goto cleanup;
    int recent_length = wcslen(recent);
    if (recent_length + 20 >= MAX_PATH) {
        CHECK(FALSE);
        goto cleanup;
    }
    swprintf(pattern, MAX_PATH, L"%ls\\NovaRecent-*.lnk", recent);

    SHAddToRecentDocs(SHARD_PATHW, target);
    char target_a[MAX_PATH];
    int bytes = WideCharToMultiByte(CP_ACP, 0, target, -1, target_a, sizeof(target_a), NULL, NULL);
    CHECK(bytes > 0);
    if (bytes > 0) SHAddToRecentDocs(SHARD_PATHA, target_a);

    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileW(pattern, &entry);
    unsigned matches = 0;
    if (search != INVALID_HANDLE_VALUE) {
        do {
            WCHAR shortcut[MAX_PATH];
            swprintf(shortcut, MAX_PATH, L"%ls\\%ls", recent, entry.cFileName);
            if (shell_link_contains_path(shortcut, target)) {
                ++matches;
                lstrcpyW(found, shortcut);
            }
        } while (FindNextFileW(search, &entry));
        FindClose(search);
    }
    CHECK(matches == 1);
    if (found[0]) DeleteFileW(found);
cleanup:
    if (created) DeleteFileW(target);
    if (tests_created) RemoveDirectoryW(tests);
}

/* Copy and delete actual nested filesystem fixtures through Shell32's public API. */
static void shell_file_operations(void)
{
    WIN32_FILE_ATTRIBUTE_DATA attribute_data;
    SetLastError(0);
    CHECK(!GetFileAttributesExW(NULL, GetFileExInfoStandard, &attribute_data) &&
          GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(!GetFileAttributesExW(L"C:\\Documents", (GET_FILEEX_INFO_LEVELS)1, &attribute_data) &&
          GetLastError() == ERROR_INVALID_PARAMETER);
    const WCHAR tests[] = L"C:\\Tests";
    BOOL tests_created = CreateDirectoryW(tests, NULL);
    if (!tests_created && GetLastError() != ERROR_ALREADY_EXISTS) {
        CHECK(FALSE);
        return;
    }
    WCHAR root[MAX_PATH], source[MAX_PATH], nested[MAX_PATH], empty[MAX_PATH];
    WCHAR destination[MAX_PATH], copied[MAX_PATH], payload[MAX_PATH], copied_payload[MAX_PATH];
    WCHAR payload2[MAX_PATH], multi_dest1[MAX_PATH], multi_dest2[MAX_PATH], short_dest[MAX_PATH];
    WCHAR multi_dest1_a_w[MAX_PATH], multi_dest2_a_w[MAX_PATH];
    swprintf(root, MAX_PATH, L"C:\\Tests\\SHFO-%lu-%lu", GetCurrentProcessId(), GetTickCount());
    swprintf(source, MAX_PATH, L"%ls\\source", root);
    swprintf(nested, MAX_PATH, L"%ls\\nested", source);
    swprintf(empty, MAX_PATH, L"%ls\\empty", nested);
    swprintf(destination, MAX_PATH, L"%ls\\destination", root);
    swprintf(copied, MAX_PATH, L"%ls\\source", destination);
    swprintf(payload, MAX_PATH, L"%ls\\payload.txt", source);
    swprintf(copied_payload, MAX_PATH, L"%ls\\payload.txt", copied);
    swprintf(payload2, MAX_PATH, L"%ls\\payload2.txt", source);
    swprintf(multi_dest1, MAX_PATH, L"%ls\\mapped1.txt", destination);
    swprintf(multi_dest2, MAX_PATH, L"%ls\\mapped2.txt", destination);
    swprintf(short_dest, MAX_PATH, L"%ls\\short-list.txt", destination);
    swprintf(multi_dest1_a_w, MAX_PATH, L"%ls\\mappedA1.txt", destination);
    swprintf(multi_dest2_a_w, MAX_PATH, L"%ls\\mappedA2.txt", destination);

    BOOL root_owned = CreateDirectoryW(root, NULL);
    BOOL fixture = root_owned && CreateDirectoryW(source, NULL) &&
                   CreateDirectoryW(nested, NULL) && CreateDirectoryW(empty, NULL) &&
                   CreateDirectoryW(destination, NULL) &&
                   write_shell_test_file(payload, "shell operation payload") &&
                   write_shell_test_file(payload2, "second mapped payload");
    CHECK(fixture);
    if (!fixture) goto cleanup;

    WIN32_FILE_ATTRIBUTE_DATA directory_before;
    CHECK(GetFileAttributesExW(root, GetFileExInfoStandard, &directory_before) &&
          (directory_before.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
          (directory_before.ftLastWriteTime.dwHighDateTime ||
           directory_before.ftLastWriteTime.dwLowDateTime));

    WCHAR from[MAX_PATH + 2] = {0}, to[MAX_PATH + 2] = {0};
    WCHAR recursive_target[MAX_PATH], recursive_to[MAX_PATH + 2] = {0};
    lstrcpyW(from, source);
    swprintf(recursive_target, MAX_PATH, L"%ls\\inside", source);
    lstrcpyW(from, source);
    lstrcpyW(recursive_to, recursive_target);
    SHFILEOPSTRUCTW recursive_copy = {0};
    recursive_copy.wFunc = FO_COPY;
    recursive_copy.pFrom = from;
    recursive_copy.pTo = recursive_to;
    recursive_copy.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI;
    CHECK(SHFileOperationW(&recursive_copy) != 0 &&
          GetFileAttributesW(recursive_target) == INVALID_FILE_ATTRIBUTES);

    /* FOF_NORECURSION operates on the local directory only. A folder copy
       keeps direct files while it leaves nested folders untouched. */
    WCHAR flat_copy[MAX_PATH], flat_payload[MAX_PATH], flat_nested[MAX_PATH];
    swprintf(flat_copy, MAX_PATH, L"%ls\\flat-copy", destination);
    swprintf(flat_payload, MAX_PATH, L"%ls\\payload.txt", flat_copy);
    swprintf(flat_nested, MAX_PATH, L"%ls\\nested", flat_copy);
    lstrcpyW(from, source);
    lstrcpyW(to, flat_copy);
    SHFILEOPSTRUCTW flat_copy_op = {0};
    flat_copy_op.wFunc = FO_COPY;
    flat_copy_op.pFrom = from;
    flat_copy_op.pTo = to;
    flat_copy_op.fFlags = FOF_NORECURSION | FOF_NOERRORUI;
    CHECK(SHFileOperationW(&flat_copy_op) == 0 && !flat_copy_op.fAnyOperationsAborted &&
          shell_test_file_matches(flat_payload, "shell operation payload") &&
          GetFileAttributesW(flat_nested) == INVALID_FILE_ATTRIBUTES);

    /* A nonrecursive delete removes direct files, but reports failure when
       child directories remain instead of silently deleting their contents. */
    WCHAR local_only[MAX_PATH], local_child[MAX_PATH], local_file[MAX_PATH];
    WCHAR child_file[MAX_PATH], local_list[MAX_PATH + 2] = {0};
    swprintf(local_only, MAX_PATH, L"%ls\\local-only", root);
    swprintf(local_child, MAX_PATH, L"%ls\\child", local_only);
    swprintf(local_file, MAX_PATH, L"%ls\\local.txt", local_only);
    swprintf(child_file, MAX_PATH, L"%ls\\child.txt", local_child);
    BOOL local_fixture = CreateDirectoryW(local_only, NULL) &&
                         CreateDirectoryW(local_child, NULL) &&
                         write_shell_test_file(local_file, "local") &&
                         write_shell_test_file(child_file, "child");
    CHECK(local_fixture);
    if (local_fixture) {
        lstrcpyW(local_list, local_only);
        SHFILEOPSTRUCTW local_delete = {0};
        local_delete.wFunc = FO_DELETE;
        local_delete.pFrom = local_list;
        local_delete.fFlags = FOF_NORECURSION | FOF_NOERRORUI;
        CHECK(SHFileOperationW(&local_delete) != 0 && local_delete.fAnyOperationsAborted &&
              GetFileAttributesW(local_file) == INVALID_FILE_ATTRIBUTES &&
              shell_test_file_matches(child_file, "child") &&
              (GetFileAttributesW(local_child) & FILE_ATTRIBUTE_DIRECTORY));
    }

    lstrcpyW(from, source);
    lstrcpyW(to, destination);
    SHFILEOPSTRUCTW copy = {0};
    copy.wFunc = FO_COPY;
    copy.pFrom = from;
    copy.pTo = to;
    copy.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI;
    int result = SHFileOperationW(&copy);
    CHECK(result == 0 && !copy.fAnyOperationsAborted);
    WCHAR copied_empty[MAX_PATH];
    swprintf(copied_empty, MAX_PATH, L"%ls\\nested\\empty", copied);
    DWORD copied_empty_attrs = GetFileAttributesW(copied_empty);
    CHECK(copied_empty_attrs != INVALID_FILE_ATTRIBUTES &&
          (copied_empty_attrs & FILE_ATTRIBUTE_DIRECTORY));
    CHECK(shell_test_file_matches(copied_payload, "shell operation payload"));

    /* The ANSI entry point must perform a real file copy and deletion too. */
    char payload_a[MAX_PATH], destination_a[MAX_PATH], copied_a[MAX_PATH];
    /* Use the actual unique wide fixture names rather than a second tick sample. */
    WideCharToMultiByte(CP_UTF8, 0, payload, -1, payload_a, sizeof(payload_a), NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, destination, -1, destination_a, sizeof(destination_a), NULL, NULL);
    snprintf(copied_a, sizeof(copied_a), "%s\\payload.txt", destination_a);
    char from_a[MAX_PATH + 2] = {0}, to_a[MAX_PATH + 2];
    lstrcpyA(from_a, payload_a);
    /* SHFILEOPSTRUCTA.pTo is a normal single-NUL path unless
       FOF_MULTIDESTFILES is set; trailing nonzero bytes catch over-scanning. */
    memset(to_a, 0x7f, sizeof(to_a));
    lstrcpyA(to_a, destination_a);
    SHFILEOPSTRUCTA copy_a = {0};
    copy_a.wFunc = FO_COPY;
    copy_a.pFrom = from_a;
    copy_a.pTo = to_a;
    copy_a.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI;
    result = SHFileOperationA(&copy_a);
    CHECK(result == 0 && !copy_a.fAnyOperationsAborted);
    WCHAR copied_a_w[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, copied_a, -1, copied_a_w, MAX_PATH);
    CHECK(shell_test_file_matches(copied_a_w, "shell operation payload"));

    /* With FOF_MULTIDESTFILES, each source maps to its own complete target
       path. Test both entry points and verify they do not append source names. */
    WCHAR multi_from[(MAX_PATH + 1) * 2] = {0};
    WCHAR multi_to[(MAX_PATH + 1) * 2] = {0};
    lstrcpyW(multi_from, payload);
    lstrcpyW(multi_from + wcslen(payload) + 1, payload2);
    lstrcpyW(multi_to, multi_dest1);
    lstrcpyW(multi_to + wcslen(multi_dest1) + 1, multi_dest2);
    SHFILEOPSTRUCTW multi_copy = {0};
    multi_copy.wFunc = FO_COPY;
    multi_copy.pFrom = multi_from;
    multi_copy.pTo = multi_to;
    multi_copy.fFlags = FOF_MULTIDESTFILES | FOF_NOCONFIRMATION | FOF_NOERRORUI;
    result = SHFileOperationW(&multi_copy);
    CHECK(result == 0 && !multi_copy.fAnyOperationsAborted &&
          shell_test_file_matches(multi_dest1, "shell operation payload") &&
          shell_test_file_matches(multi_dest2, "second mapped payload"));

    /* A collision fails cleanly by default and marks a silent failure as
       aborted. FOF_RENAMEONCOLLISION preserves both real files. */
    WCHAR collision_from[MAX_PATH + 2] = {0}, collision_to[MAX_PATH + 2] = {0};
    lstrcpyW(collision_from, payload);
    lstrcpyW(collision_to, multi_dest1);
    SHFILEOPSTRUCTW collision_copy = {0};
    collision_copy.wFunc = FO_COPY;
    collision_copy.pFrom = collision_from;
    collision_copy.pTo = collision_to;
    collision_copy.fFlags = FOF_NOERRORUI;
    result = SHFileOperationW(&collision_copy);
    CHECK(result != 0 && collision_copy.fAnyOperationsAborted &&
          shell_test_file_matches(multi_dest1, "shell operation payload"));

    WCHAR collision_renamed[MAX_PATH];
    swprintf(collision_renamed, MAX_PATH, L"%ls\\mapped1 (2).txt", destination);
    collision_copy.fFlags = FOF_NOERRORUI | FOF_RENAMEONCOLLISION;
    result = SHFileOperationW(&collision_copy);
    CHECK(result == 0 && !collision_copy.fAnyOperationsAborted &&
          shell_test_file_matches(multi_dest1, "shell operation payload") &&
          shell_test_file_matches(collision_renamed, "shell operation payload"));

    WCHAR short_to[MAX_PATH + 2] = {0};
    lstrcpyW(short_to, short_dest);
    SHFILEOPSTRUCTW short_multi_copy = {0};
    short_multi_copy.wFunc = FO_COPY;
    short_multi_copy.pFrom = multi_from;
    short_multi_copy.pTo = short_to;
    short_multi_copy.fFlags = FOF_MULTIDESTFILES | FOF_NOCONFIRMATION | FOF_NOERRORUI;
    CHECK(SHFileOperationW(&short_multi_copy) != 0 &&
          GetFileAttributesW(short_dest) == INVALID_FILE_ATTRIBUTES);

    char payload2_a[MAX_PATH], multi_dest1_a[MAX_PATH], multi_dest2_a[MAX_PATH];
    WideCharToMultiByte(CP_UTF8, 0, payload2, -1, payload2_a, sizeof(payload2_a), NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, multi_dest1_a_w, -1, multi_dest1_a, sizeof(multi_dest1_a), NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, multi_dest2_a_w, -1, multi_dest2_a, sizeof(multi_dest2_a), NULL, NULL);
    char multi_from_a[(MAX_PATH + 1) * 2] = {0};
    char multi_to_a[(MAX_PATH + 1) * 2] = {0};
    lstrcpyA(multi_from_a, payload_a);
    lstrcpyA(multi_from_a + strlen(payload_a) + 1, payload2_a);
    lstrcpyA(multi_to_a, multi_dest1_a);
    lstrcpyA(multi_to_a + strlen(multi_dest1_a) + 1, multi_dest2_a);
    SHFILEOPSTRUCTA multi_copy_a = {0};
    multi_copy_a.wFunc = FO_COPY;
    multi_copy_a.pFrom = multi_from_a;
    multi_copy_a.pTo = multi_to_a;
    multi_copy_a.fFlags = FOF_MULTIDESTFILES | FOF_NOCONFIRMATION | FOF_NOERRORUI;
    result = SHFileOperationA(&multi_copy_a);
    CHECK(result == 0 && !multi_copy_a.fAnyOperationsAborted &&
          shell_test_file_matches(multi_dest1_a_w, "shell operation payload") &&
          shell_test_file_matches(multi_dest2_a_w, "second mapped payload"));

    char copied_list_a[MAX_PATH + 2] = {0};
    lstrcpyA(copied_list_a, copied_a);
    SHFILEOPSTRUCTA delete_a = {0};
    delete_a.wFunc = FO_DELETE;
    delete_a.pFrom = copied_list_a;
    delete_a.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI;
    result = SHFileOperationA(&delete_a);
    CHECK(result == 0 && !delete_a.fAnyOperationsAborted &&
          GetFileAttributesW(copied_a_w) == INVALID_FILE_ATTRIBUTES);

    WCHAR move_from[MAX_PATH + 2] = {0};
    lstrcpyW(move_from, payload);
    SHFILEOPSTRUCTW move = {0};
    move.wFunc = FO_MOVE;
    move.pFrom = move_from;
    move.pTo = to;
    move.fFlags = FOF_NOERRORUI;
    result = SHFileOperationW(&move);
    WCHAR moved_payload[MAX_PATH];
    swprintf(moved_payload, MAX_PATH, L"%ls\\payload.txt", destination);
    CHECK(result == 0 && !move.fAnyOperationsAborted &&
          GetFileAttributesW(payload) == INVALID_FILE_ATTRIBUTES &&
          shell_test_file_matches(moved_payload, "shell operation payload"));

    /* Missing paths must fail instead of reporting a successful partial operation. */
    WCHAR missing[MAX_PATH + 2] = L"C:\\Tests\\SHFO-missing\\nope.txt";
    SHFILEOPSTRUCTW bad_copy = {0};
    bad_copy.wFunc = FO_COPY;
    bad_copy.pFrom = missing;
    bad_copy.pTo = to;
    bad_copy.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI;
    CHECK(SHFileOperationW(&bad_copy) != 0 && bad_copy.fAnyOperationsAborted);
    SHFILEOPSTRUCTW bad_delete = {0};
    bad_delete.wFunc = FO_DELETE;
    bad_delete.pFrom = missing;
    bad_delete.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI;
    CHECK(SHFileOperationW(&bad_delete) != 0 && bad_delete.fAnyOperationsAborted);

cleanup:
    /* Exercise recursive delete on a tree that includes an empty subdirectory. */
    if (root_owned && GetFileAttributesW(root) != INVALID_FILE_ATTRIBUTES) {
        WCHAR root_list[MAX_PATH + 2] = {0};
        lstrcpyW(root_list, root);
        SHFILEOPSTRUCTW del = {0};
        del.wFunc = FO_DELETE;
        del.pFrom = root_list;
        del.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI;
        CHECK(SHFileOperationW(&del) == 0 && !del.fAnyOperationsAborted);
        CHECK(GetFileAttributesW(root) == INVALID_FILE_ATTRIBUTES);
    }
    if (tests_created) RemoveDirectoryW(tests);
}

static void toolbar_button_width(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    HWND toolbar = CreateWindowExW(0, TOOLBARCLASSNAMEW, NULL,
                                   WS_CHILD | TBSTYLE_LIST, 0, 0, 240, 32,
                                   GetDesktopWindow(), NULL, GetModuleHandleW(NULL), NULL);
    CHECK(toolbar != NULL);
    if (!toolbar) { FreeLibrary(comctl); return; }
    CHECK(SendMessageW(toolbar, TB_GETUNICODEFORMAT, 0, 0));
    CHECK(SendMessageW(toolbar, TB_SETUNICODEFORMAT, FALSE, 0));
    CHECK(!SendMessageW(toolbar, TB_GETUNICODEFORMAT, 0, 0));
    CHECK(!SendMessageW(toolbar, TB_SETUNICODEFORMAT, TRUE, 0));
    CHECK(SendMessageW(toolbar, TB_GETUNICODEFORMAT, 0, 0));
    TBBUTTON button = { .iBitmap = -1, .idCommand = 7, .fsState = TBSTATE_ENABLED,
                        .fsStyle = BTNS_BUTTON, .iString = -1 };
    CHECK(SendMessageW(toolbar, TB_ADDBUTTONSW, 1, (LPARAM)&button));
    CHECK(SendMessageW(toolbar, TB_SETBUTTONWIDTH, 0, MAKELONG(80, 100)));
    RECT item = {0};
    CHECK(SendMessageW(toolbar, TB_GETITEMRECT, 0, (LPARAM)&item) &&
          item.right - item.left >= 80 && item.right - item.left <= 100);
    /* wParam is reserved by TB_SETBUTTONWIDTH; min/max come from lParam. */
    CHECK(SendMessageW(toolbar, TB_SETBUTTONWIDTH, 1, MAKELONG(80, 100)));
    CHECK(!SendMessageW(toolbar, TB_SETBUTTONWIDTH, 0, MAKELONG(101, 100)));
    CHECK(SendMessageW(toolbar, TB_SETBUTTONWIDTH, 0, MAKELONG(0, 0)));
    CHECK(SendMessageW(toolbar, TB_GETITEMRECT, 0, (LPARAM)&item) &&
          item.right - item.left > 0 && item.right - item.left < 80);
    DestroyWindow(toolbar);
    FreeLibrary(comctl);
}

static void toolbar_wrap_layout(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    HWND toolbar = CreateWindowExW(0, TOOLBARCLASSNAMEW, NULL,
                                   WS_CHILD | WS_VISIBLE | TBSTYLE_WRAPABLE | CCS_NORESIZE | CCS_NOPARENTALIGN,
                                   0, 0, 400, 96, GetDesktopWindow(), NULL,
                                   GetModuleHandleW(NULL), NULL);
    CHECK(toolbar != NULL);
    if (!toolbar) { FreeLibrary(comctl); return; }
    SendMessageW(toolbar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    SendMessageW(toolbar, TB_SETBUTTONSIZE, 0, MAKELONG(60, 24));
    TBBUTTON buttons[3] = {0};
    for (int i = 0; i < ARRAYSIZE(buttons); ++i) {
        buttons[i].iBitmap = -1;
        buttons[i].idCommand = 20 + i;
        buttons[i].fsState = TBSTATE_ENABLED;
        buttons[i].fsStyle = BTNS_BUTTON;
        buttons[i].iString = -1;
    }
    CHECK(SendMessageW(toolbar, TB_ADDBUTTONSW, ARRAYSIZE(buttons), (LPARAM)buttons));
    RECT first = {0}, last = {0};
    CHECK(SendMessageW(toolbar, TB_GETITEMRECT, 0, (LPARAM)&first));
    CHECK(SendMessageW(toolbar, TB_GETITEMRECT, 2, (LPARAM)&last));
    CHECK(SendMessageW(toolbar, TB_GETROWS, 0, 0) == 1 && first.top == last.top);

    SetWindowPos(toolbar, NULL, 0, 0, 100, 96, SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(SendMessageW(toolbar, TB_GETROWS, 0, 0) == 3);
    RECT second = {0};
    CHECK(SendMessageW(toolbar, TB_GETITEMRECT, 1, (LPARAM)&second));
    CHECK(SendMessageW(toolbar, TB_GETITEMRECT, 2, (LPARAM)&last));
    CHECK(second.top > first.top && last.top > second.top);

    SetWindowPos(toolbar, NULL, 0, 0, 400, 96, SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(SendMessageW(toolbar, TB_SETSTATE, 20, MAKELONG(TBSTATE_ENABLED | TBSTATE_WRAP, 0)));
    CHECK(SendMessageW(toolbar, TB_GETITEMRECT, 0, (LPARAM)&first));
    CHECK(SendMessageW(toolbar, TB_GETITEMRECT, 1, (LPARAM)&second));
    CHECK(second.top > first.top);
    CHECK(SendMessageW(toolbar, TB_GETROWS, 0, 0) == 2);
    DestroyWindow(toolbar);
    FreeLibrary(comctl);
}

static void statusbar_parts_and_text(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    HWND status = CreateWindowExW(0, STATUSCLASSNAMEW, NULL,
                                  WS_CHILD | WS_VISIBLE, 0, 0, 320, 24,
                                  GetDesktopWindow(), NULL, GetModuleHandleW(NULL), NULL);
    CHECK(status != NULL);
    if (!status) { FreeLibrary(comctl); return; }

    int edges[] = {80, 200, -1};
    CHECK(SendMessageW(status, SB_SETPARTS, ARRAYSIZE(edges), (LPARAM)edges));
    int actual[3] = {0};
    CHECK(SendMessageW(status, SB_GETPARTS, ARRAYSIZE(actual), (LPARAM)actual) == ARRAYSIZE(edges));
    CHECK(actual[0] == edges[0] && actual[1] == edges[1] && actual[2] == edges[2]);

    const WCHAR label[] = L"Ready \u2713";
    CHECK(SendMessageW(status, SB_SETTEXTW, 1, (LPARAM)label));
    WCHAR text[32] = {0};
    LRESULT packed = SendMessageW(status, SB_GETTEXTW, 1, (LPARAM)text);
    CHECK(LOWORD(packed) == ARRAYSIZE(label) - 1);
    CHECK(wcscmp(text, label) == 0);
    CHECK(LOWORD(SendMessageW(status, SB_GETTEXTLENGTHW, 1, 0)) == ARRAYSIZE(label) - 1);

    RECT before = {0}, after = {0};
    CHECK(SendMessageW(status, SB_GETRECT, 2, (LPARAM)&before));
    CHECK(before.right > before.left);
    CHECK(SetWindowPos(status, NULL, 0, 0, 400, 24, SWP_NOZORDER | SWP_NOACTIVATE));
    CHECK(SendMessageW(status, SB_GETPARTS, ARRAYSIZE(actual), (LPARAM)actual) == ARRAYSIZE(edges));
    CHECK(actual[0] == edges[0] && actual[1] == edges[1] && actual[2] == edges[2]);
    CHECK(SendMessageW(status, SB_GETRECT, 2, (LPARAM)&after));
    CHECK(after.right > after.left && after.right > before.right);

    DestroyWindow(status);
    FreeLibrary(comctl);
}

static void tab_capacity(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    HWND tabs = CreateWindowExW(0, WC_TABCONTROLW, NULL, WS_CHILD | WS_VISIBLE,
                                0, 0, 480, 32, GetDesktopWindow(), NULL,
                                GetModuleHandleW(NULL), NULL);
    CHECK(tabs != NULL);
    if (tabs) {
        for (int i = 0; i < 96; ++i) {
            WCHAR caption[24];
            swprintf(caption, ARRAYSIZE(caption), L"Tab %d", i);
            TCITEMW item = {.mask = TCIF_TEXT | TCIF_PARAM, .pszText = caption,
                            .lParam = (LPARAM)(i + 1000)};
            CHECK(SendMessageW(tabs, TCM_INSERTITEMW, (WPARAM)i, (LPARAM)&item) == i);
        }
        CHECK(SendMessageW(tabs, TCM_GETITEMCOUNT, 0, 0) == 96);
        CHECK(SendMessageW(tabs, TCM_GETCURSEL, 0, 0) == 0);
        CHECK(SendMessageW(tabs, TCM_GETCURFOCUS, 0, 0) == 0);
        CHECK(SendMessageW(tabs, TCM_SETCURSEL, 2, 0) == 0);
        CHECK(SendMessageW(tabs, TCM_SETCURFOCUS, 73, 0) == 0);
        CHECK(SendMessageW(tabs, TCM_GETCURSEL, 0, 0) == 2 &&
              SendMessageW(tabs, TCM_GETCURFOCUS, 0, 0) == 73);
        ValidateRect(tabs, NULL);
        CHECK(SendMessageW(tabs, TCM_SETMINTABWIDTH, 0, 200) == 0);
        RECT tab_rect = {0};
        CHECK(SendMessageW(tabs, TCM_GETITEMRECT, 0, (LPARAM)&tab_rect));
        CHECK(tab_rect.right - tab_rect.left >= 200);
        CHECK(GetUpdateRect(tabs, NULL, FALSE));
        ValidateRect(tabs, NULL);
        CHECK(SendMessageW(tabs, TCM_SETMINTABWIDTH, 0, 200) == 200);
        CHECK(!GetUpdateRect(tabs, NULL, FALSE));
        CHECK(SendMessageW(tabs, TCM_SETITEMSIZE, 0, MAKELONG(0, 40)) == 0);
        CHECK(SendMessageW(tabs, TCM_GETITEMRECT, 0, (LPARAM)&tab_rect));
        CHECK(tab_rect.bottom - tab_rect.top == 40 && GetUpdateRect(tabs, NULL, FALSE));
        ValidateRect(tabs, NULL);
        CHECK(SendMessageW(tabs, TCM_SETITEMSIZE, 0, MAKELONG(0, 40)) == MAKELONG(0, 40));
        CHECK(!GetUpdateRect(tabs, NULL, FALSE));
        SendMessageW(tabs, TCM_SETCURFOCUS, 96, 0);
        CHECK(SendMessageW(tabs, TCM_GETCURSEL, 0, 0) == 2 &&
              SendMessageW(tabs, TCM_GETCURFOCUS, 0, 0) == 73);
        WCHAR actual[24] = {0};
        TCITEMW item = {.mask = TCIF_TEXT | TCIF_PARAM, .pszText = actual,
                        .cchTextMax = ARRAYSIZE(actual)};
        CHECK(SendMessageW(tabs, TCM_GETITEMW, 73, (LPARAM)&item));
        CHECK(!lstrcmpW(actual, L"Tab 73") && item.lParam == 1073);
        CHECK(SendMessageW(tabs, TCM_DELETEALLITEMS, 0, 0));
        CHECK(SendMessageW(tabs, TCM_GETITEMCOUNT, 0, 0) == 0);
        CHECK(SendMessageW(tabs, TCM_GETCURFOCUS, 0, 0) == -1);
        DestroyWindow(tabs);
    }
    FreeLibrary(comctl);
}

static void treeview_extended_style(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    HWND tree = CreateWindowExW(0, WC_TREEVIEWW, NULL,
                                WS_CHILD | TVS_HASBUTTONS, 0, 0, 180, 160,
                                GetDesktopWindow(), NULL, GetModuleHandleW(NULL), NULL);
    CHECK(tree != NULL);
    if (tree) {
        CHECK(SendMessageW(tree, TVM_SETEXTENDEDSTYLE, TVS_EX_AUTOHSCROLL,
                           TVS_EX_AUTOHSCROLL) == 0);
        CHECK(SendMessageW(tree, TVM_SETEXTENDEDSTYLE, TVS_EX_AUTOHSCROLL, 0) == TVS_EX_AUTOHSCROLL);
        DestroyWindow(tree);
    }
    FreeLibrary(comctl);
}

static void treeview_ctrl_navigation_scroll(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    HWND tree = CreateWindowExW(0, WC_TREEVIEWW, NULL,
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASBUTTONS,
                                0, 0, 240, 96, GetDesktopWindow(), NULL,
                                GetModuleHandleW(NULL), NULL);
    CHECK(tree != NULL);
    if (tree) {
        HTREEITEM items[32] = {0};
        WCHAR label[24];
        for (int i = 0; i < ARRAYSIZE(items); ++i) {
            wsprintfW(label, L"Keyboard item %02d", i);
            TVINSERTSTRUCTW insert = {
                .hParent = TVI_ROOT,
                .hInsertAfter = TVI_LAST,
                .item = {.mask = TVIF_TEXT, .pszText = label},
            };
            items[i] = (HTREEITEM)SendMessageW(tree, TVM_INSERTITEMW, 0, (LPARAM)&insert);
            CHECK(items[i] != NULL);
        }
        CHECK(SendMessageW(tree, TVM_SELECTITEM, TVGN_CARET, (LPARAM)items[20]));
        HTREEITEM caret = (HTREEITEM)SendMessageW(tree, TVM_GETNEXTITEM, TVGN_CARET, 0);
        CHECK(TreeView_GetNextSelected(tree, NULL) == caret);
        CHECK(TreeView_GetNextSelected(tree, caret) == NULL);
        HTREEITEM top = (HTREEITEM)SendMessageW(tree, TVM_GETNEXTITEM, TVGN_FIRSTVISIBLE, 0);
        CHECK(caret == items[20] && top && top != items[0]);

        BYTE saved_keys[256], ctrl_keys[256];
        BOOL have_keys = GetKeyboardState(saved_keys);
        CHECK(have_keys);
        if (have_keys) {
            memcpy(ctrl_keys, saved_keys, sizeof(ctrl_keys));
            ctrl_keys[VK_CONTROL] |= 0x80;
            CHECK(SetKeyboardState(ctrl_keys));
            SendMessageW(tree, WM_KEYDOWN, VK_UP, 0);
            CHECK(SetKeyboardState(saved_keys));
            CHECK((HTREEITEM)SendMessageW(tree, TVM_GETNEXTITEM, TVGN_CARET, 0) == caret);
            HTREEITEM after_up = (HTREEITEM)SendMessageW(tree, TVM_GETNEXTITEM, TVGN_FIRSTVISIBLE, 0);
            CHECK(after_up && after_up != top);

            CHECK(SetKeyboardState(ctrl_keys));
            SendMessageW(tree, WM_KEYDOWN, VK_HOME, 0);
            CHECK(SetKeyboardState(saved_keys));
            CHECK((HTREEITEM)SendMessageW(tree, TVM_GETNEXTITEM, TVGN_FIRSTVISIBLE, 0) == items[0]);
            CHECK((HTREEITEM)SendMessageW(tree, TVM_GETNEXTITEM, TVGN_CARET, 0) == caret);

            CHECK(SetKeyboardState(ctrl_keys));
            SendMessageW(tree, WM_KEYDOWN, VK_END, 0);
            CHECK(SetKeyboardState(saved_keys));
            int visible = (int)SendMessageW(tree, TVM_GETVISIBLECOUNT, 0, 0);
            int last_top = ARRAYSIZE(items) - visible;
            if (last_top < 0) last_top = 0;
            CHECK((HTREEITEM)SendMessageW(tree, TVM_GETNEXTITEM, TVGN_FIRSTVISIBLE, 0) ==
                  items[last_top]);
            CHECK((HTREEITEM)SendMessageW(tree, TVM_GETNEXTITEM, TVGN_CARET, 0) == caret);
        }
        DestroyWindow(tree);
    }
    FreeLibrary(comctl);
}

static void treeview_fullrow_selection_outline(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    HWND tree = CreateWindowExW(0, WC_TREEVIEWW, NULL,
        WS_CHILD | WS_VISIBLE | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT,
        300, 365, 240, 56, GetDesktopWindow(), NULL, GetModuleHandleW(NULL), NULL);
    CHECK(tree != NULL);
    if (tree) {
        SendMessageW(tree, TVM_SETBKCOLOR, 0, RGB(243, 243, 243));
        TVINSERTSTRUCTW insert = {
            .hParent = TVI_ROOT,
            .hInsertAfter = TVI_LAST,
            .item = {.mask = TVIF_TEXT, .pszText = L"Selected navigation row"},
        };
        HTREEITEM item = (HTREEITEM)SendMessageW(tree, TVM_INSERTITEMW, 0,
                                                 (LPARAM)&insert);
        CHECK(item != NULL);
        CHECK(item && SendMessageW(tree, TVM_SELECTITEM, TVGN_CARET, (LPARAM)item));
        UpdateWindow(tree);

        union { RECT rect; HTREEITEM item; } row;
        memset(&row, 0, sizeof(row));
        row.item = item;
        CHECK(item && SendMessageW(tree, TVM_GETITEMRECT, FALSE, (LPARAM)&row.rect));
        HDC dc = GetDC(tree);
        CHECK(dc != NULL);
        if (dc && item) {
            COLORREF border = GetPixel(dc, 120, row.rect.top);
            COLORREF fill = GetPixel(dc, 120, row.rect.top + 4);
            COLORREF corner = GetPixel(dc, row.rect.left, row.rect.top);
            CHECK(border == RGB(133, 195, 231));
            CHECK(fill == RGB(209, 227, 245));
            CHECK(corner == RGB(243, 243, 243));
        }
        if (dc) ReleaseDC(tree, dc);
        DestroyWindow(tree);
    }
    FreeLibrary(comctl);
}

static int listview_ownerdata_display_notifications;
static int listview_ownerdata_display_index;
static int listview_ownerdata_display_subitem;
static LRESULT CALLBACK listview_ownerdata_test_parent(HWND h, UINT msg, WPARAM wp, LPARAM lp);

static void listview_ownerdata_count(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    WNDCLASSW cls = {0};
    cls.lpfnWndProc = listview_ownerdata_test_parent;
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpszClassName = L"dlltest_listview_ownerdata_parent";
    RegisterClassW(&cls);
    HWND parent = CreateWindowExW(0, cls.lpszClassName, L"", WS_POPUP | WS_VISIBLE,
                                  0, 0, 340, 200, GetDesktopWindow(), NULL,
                                  cls.hInstance, NULL);
    CHECK(parent != NULL);
    HWND list = parent ? CreateWindowExW(0, WC_LISTVIEWW, NULL,
                                WS_CHILD | WS_VISIBLE | LVS_NOSCROLL | LVS_REPORT |
                                    LVS_OWNERDATA | LVS_NOCOLUMNHEADER,
                                0, 0, 320, 180, parent, NULL,
                                cls.hInstance, NULL) : NULL;
    CHECK(list != NULL);
    if (list) {
        UpdateWindow(list);
        ValidateRect(list, NULL);
        CHECK(SendMessageW(list, LVM_SETITEMCOUNT, 128, LVSICF_NOINVALIDATEALL));
        CHECK(SendMessageW(list, LVM_GETITEMCOUNT, 0, 0) == 128);
        CHECK(!GetUpdateRect(list, NULL, FALSE));
        CHECK(SendMessageW(list, LVM_SETITEMCOUNT, 256, 0));
        CHECK(SendMessageW(list, LVM_GETITEMCOUNT, 0, 0) == 256);
        CHECK(GetUpdateRect(list, NULL, FALSE));
        listview_ownerdata_display_notifications = 0;
        listview_ownerdata_display_index = listview_ownerdata_display_subitem = -1;
        WCHAR row_text[32] = {0};
        LVITEMW row = {.iSubItem = 0, .pszText = row_text,
                       .cchTextMax = ARRAYSIZE(row_text)};
        CHECK(SendMessageW(list, LVM_GETITEMTEXTW, 23, (LPARAM)&row) == 11 &&
              !lstrcmpW(row_text, L"Virtual row"));
        CHECK(listview_ownerdata_display_notifications > 0 &&
              listview_ownerdata_display_index == 23 &&
              listview_ownerdata_display_subitem == 0);
        DestroyWindow(list);
    }
    if (parent) DestroyWindow(parent);
    FreeLibrary(comctl);
}

static void listview_tile_contract(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    HWND list = CreateWindowExW(0, WC_LISTVIEWW, NULL,
                                WS_CHILD | WS_VISIBLE | LVS_REPORT,
                                300, 300, 500, 220, GetDesktopWindow(), NULL,
                                GetModuleHandleW(NULL), NULL);
    CHECK(list != NULL);
    if (list) {
        for (int i = 0; i < 3; ++i) {
            WCHAR name[32];
            wsprintfW(name, L"Tile item %d", i);
            LVITEMW item = {.mask = LVIF_TEXT, .iItem = i, .pszText = name};
            CHECK(SendMessageW(list, LVM_INSERTITEMW, 0, (LPARAM)&item) == i);
            LVITEMW sub = {.iItem = i, .iSubItem = 1, .pszText = L"Primary metadata"};
            CHECK(SendMessageW(list, LVM_SETITEMTEXTW, i, (LPARAM)&sub));
            sub.iSubItem = 2;
            sub.pszText = L"Secondary metadata";
            CHECK(SendMessageW(list, LVM_SETITEMTEXTW, i, (LPARAM)&sub));
        }
        LVTILEVIEWINFO view = {
            .cbSize = sizeof(view),
            .dwMask = LVTVIM_TILESIZE | LVTVIM_COLUMNS,
            .dwFlags = LVTVIF_FIXEDSIZE,
            .sizeTile = {.cx = 190, .cy = 88},
            .cLines = 2,
        };
        CHECK(SendMessageW(list, LVM_SETTILEVIEWINFO, 0, (LPARAM)&view));
        CHECK(SendMessageW(list, LVM_SETVIEW, LV_VIEW_TILE, 0) == 1);
        CHECK(SendMessageW(list, LVM_GETVIEW, 0, 0) == LV_VIEW_TILE);
        LVTILEVIEWINFO read_view = {.cbSize = sizeof(read_view), .dwMask = LVTVIM_TILESIZE | LVTVIM_COLUMNS};
        CHECK(SendMessageW(list, LVM_GETTILEVIEWINFO, 0, (LPARAM)&read_view));
        CHECK(read_view.sizeTile.cx == 190 && read_view.sizeTile.cy == 88 && read_view.cLines == 2);

        UINT columns[] = {1, 2};
        int formats[] = {LVCFMT_LEFT, LVCFMT_RIGHT};
        LVTILEINFO tile = {.cbSize = sizeof(tile), .iItem = 1, .cColumns = 2,
                           .puColumns = columns, .piColFmt = formats};
        CHECK(SendMessageW(list, LVM_SETTILEINFO, 0, (LPARAM)&tile));
        UINT read_columns[] = {0, 0};
        int read_formats[] = {-1, -1};
        LVTILEINFO read_tile = {.cbSize = sizeof(read_tile), .iItem = 1, .cColumns = 2,
                                .puColumns = read_columns, .piColFmt = read_formats};
        CHECK(SendMessageW(list, LVM_GETTILEINFO, 0, (LPARAM)&read_tile));
        CHECK(read_tile.cColumns == 2 && read_columns[0] == 1 && read_columns[1] == 2 &&
              read_formats[0] == LVCFMT_LEFT && read_formats[1] == LVCFMT_RIGHT);

        RECT r0 = {.left = LVIR_BOUNDS}, r1 = {.left = LVIR_BOUNDS}, r2 = {.left = LVIR_BOUNDS};
        CHECK(SendMessageW(list, LVM_GETITEMRECT, 0, (LPARAM)&r0));
        CHECK(SendMessageW(list, LVM_GETITEMRECT, 1, (LPARAM)&r1));
        CHECK(SendMessageW(list, LVM_GETITEMRECT, 2, (LPARAM)&r2));
        CHECK(r1.left > r0.left && r2.top > r0.top);
        LVHITTESTINFO hit = {.pt = {.x = (r1.left + r1.right) / 2, .y = (r1.top + r1.bottom) / 2}};
        CHECK(SendMessageW(list, LVM_HITTEST, 0, (LPARAM)&hit) == 1 && (hit.flags & LVHT_ONITEM));
        LVITEMW state = {.state = LVIS_SELECTED, .stateMask = LVIS_SELECTED};
        CHECK(SendMessageW(list, LVM_SETITEMSTATE, 1, (LPARAM)&state));
        CHECK(SendMessageW(list, LVM_GETITEMSTATE, 1, LVIS_SELECTED) & LVIS_SELECTED);
        CHECK((DWORD)SendMessageW(list, LVM_GETITEMSPACING, FALSE, 0) != 0);
        CHECK(SendMessageW(list, LVM_SETVIEW, LV_VIEW_DETAILS, 0) == 1);
        CHECK(SendMessageW(list, LVM_GETVIEW, 0, 0) == LV_VIEW_DETAILS);
        DestroyWindow(list);
    }
    FreeLibrary(comctl);
}

static void imagelist_resize_contract(void)
{
    HIMAGELIST images = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 1, 1);
    CHECK(images != NULL);
    if (!images) return;
    HICON icon = LoadIconW(NULL, (LPCWSTR)(UINT_PTR)32512);
    CHECK(icon != NULL && ImageList_ReplaceIcon(images, -1, icon) == 0);
    CHECK(!ImageList_SetIconSize(images, 0, 16));
    CHECK(ImageList_GetImageCount(images) == 1);
    int cx = 0, cy = 0;
    CHECK(ImageList_GetIconSize(images, &cx, &cy) && cx == 16 && cy == 16);
    CHECK(ImageList_SetIconSize(images, 24, 20));
    CHECK(ImageList_GetImageCount(images) == 0);
    CHECK(ImageList_GetIconSize(images, &cx, &cy) && cx == 24 && cy == 20);
    ImageList_Destroy(images);
}

static int header_click_ansi, header_click_wide, header_changing_ansi, header_changed_ansi;
static int listview_test_notify_format, listview_column_clicks, listview_column_click_item,
           listview_column_click_subitem, listview_header_clicks;
static LRESULT CALLBACK header_test_parent(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp;
    if (msg == WM_NOTIFY && lp) {
        NMHDR *header = (NMHDR *)lp;
        if (header->code == HDN_ITEMCLICKA) {
            NMHEADERA *notify = (NMHEADERA *)lp;
            header_click_ansi += notify->iItem == 0 && notify->pitem == NULL;
            return 0;
        }
        if (header->code == HDN_ITEMCLICKW) {
            NMHEADERW *notify = (NMHEADERW *)lp;
            header_click_wide += notify->iItem == 0 && notify->pitem == NULL;
            return 0;
        }
        if (header->code == HDN_ITEMCHANGINGA) {
            NMHEADERA *notify = (NMHEADERA *)lp;
            if (notify->iItem == 0 && notify->pitem &&
                (notify->pitem->mask & (HDI_WIDTH | HDI_TEXT)) == (HDI_WIDTH | HDI_TEXT) &&
                notify->pitem->pszText && !lstrcmpA(notify->pitem->pszText, "Column A")) {
                header_changing_ansi++;
                notify->pitem->cxy = 123;
                lstrcpyA(notify->pitem->pszText, "Renamed");
            }
            return 0;
        }
        if (header->code == HDN_ITEMCHANGEDA) {
            NMHEADERA *notify = (NMHEADERA *)lp;
            header_changed_ansi += notify->pitem && notify->pitem->cxy == 123;
            return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static LRESULT CALLBACK listview_header_test_parent(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp;
    if (msg == WM_NOTIFY && lp) {
        NMHDR *header = (NMHDR *)lp;
        if (header->code == HDN_ITEMCLICKA || header->code == HDN_ITEMCLICKW) {
            listview_header_clicks++;
            return 0;
        }
        if (header->code == LVN_COLUMNCLICK) {
            NMLISTVIEW *notify = (NMLISTVIEW *)lp;
            listview_column_clicks++;
            listview_column_click_item = notify->iItem;
            listview_column_click_subitem = notify->iSubItem;
            return 0;
        }
    }
    if (msg == WM_NOTIFYFORMAT && lp == NF_QUERY)
        return listview_test_notify_format ? NFR_ANSI : NFR_UNICODE;
    return DefWindowProcW(h, msg, wp, lp);
}

static LRESULT CALLBACK listview_ownerdata_test_parent(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp;
    if (msg == WM_NOTIFY && lp) {
        NMHDR *header = (NMHDR *)lp;
        if (header->code == LVN_GETDISPINFOW) {
            NMLVDISPINFOW *notify = (NMLVDISPINFOW *)lp;
            listview_ownerdata_display_notifications++;
            listview_ownerdata_display_index = notify->item.iItem;
            listview_ownerdata_display_subitem = notify->item.iSubItem;
            if ((notify->item.mask & LVIF_TEXT) && notify->item.pszText &&
                notify->item.cchTextMax > 0)
                lstrcpynW(notify->item.pszText, L"Virtual row", notify->item.cchTextMax);
            if (notify->item.mask & LVIF_IMAGE) notify->item.iImage = 0;
            return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void listview_header_column_click(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    WNDCLASSW cls = {0};
    cls.lpfnWndProc = listview_header_test_parent;
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpszClassName = L"dlltest_listview_header_parent";
    RegisterClassW(&cls);
    HWND parent = CreateWindowExW(0, cls.lpszClassName, L"", WS_POPUP,
                                  0, 0, 240, 80, GetDesktopWindow(), NULL,
                                  cls.hInstance, NULL);
    CHECK(parent != NULL);
    for (int mode = 0; parent && mode < 3; mode++) {
        int ansi = mode == 1, nosort = mode == 2;
        listview_test_notify_format = ansi;
        DWORD style = WS_CHILD | LVS_REPORT | (nosort ? LVS_NOSORTHEADER : 0);
        HWND list = CreateWindowExW(0, WC_LISTVIEWW, NULL, style,
                                    0, 0, 220, 60, parent, NULL, cls.hInstance, NULL);
        CHECK(list != NULL);
        if (!list) continue;
        LVCOLUMNW col = {.mask = LVCF_WIDTH | LVCF_TEXT, .cx = 100, .pszText = L"Column"};
        CHECK(SendMessageW(list, LVM_INSERTCOLUMNW, 0, (LPARAM)&col) == 0);
        HWND header = (HWND)SendMessageW(list, LVM_GETHEADER, 0, 0);
        CHECK(header != NULL);
        listview_column_clicks = listview_header_clicks = 0;
        listview_column_click_item = listview_column_click_subitem = -99;
        if (header) {
            LONG_PTR hstyle = GetWindowLongPtrW(header, GWL_STYLE);
            CHECK(!!(hstyle & HDS_BUTTONS) == !nosort);
            SendMessageW(header, HDM_SETUNICODEFORMAT, !ansi, 0);
            SendMessageW(header, WM_LBUTTONDOWN, 0, MAKELPARAM(20, 10));
            SendMessageW(header, WM_LBUTTONUP, 0, MAKELPARAM(20, 10));
        }
        if (!nosort) {
            CHECK(listview_header_clicks == 1);
            CHECK(listview_column_clicks == 1 && listview_column_click_item == -1 &&
                  listview_column_click_subitem == 0);
        } else {
            CHECK(listview_header_clicks == 0 && listview_column_clicks == 0);
        }
        DestroyWindow(list);
    }
    if (parent) DestroyWindow(parent);
    UnregisterClassW(cls.lpszClassName, cls.hInstance);
    FreeLibrary(comctl);
}

static void header_unicode_format(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    HWND header = CreateWindowExW(0, WC_HEADERW, NULL, WS_CHILD,
                                  0, 0, 200, 24, GetDesktopWindow(), NULL,
                                  GetModuleHandleW(NULL), NULL);
    CHECK(header != NULL);
    if (header) {
        CHECK(SendMessageW(header, HDM_GETUNICODEFORMAT, 0, 0));
        CHECK(SendMessageW(header, HDM_SETUNICODEFORMAT, FALSE, 0));
        CHECK(!SendMessageW(header, HDM_GETUNICODEFORMAT, 0, 0));
        CHECK(!SendMessageW(header, HDM_SETUNICODEFORMAT, TRUE, 0));
        CHECK(SendMessageW(header, HDM_GETUNICODEFORMAT, 0, 0));
        DestroyWindow(header);
    }
    FreeLibrary(comctl);
}

static void header_ansi_notifications(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    WNDCLASSW cls = {0};
    cls.lpfnWndProc = header_test_parent;
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpszClassName = L"dlltest_header_parent";
    RegisterClassW(&cls);
    HWND parent = CreateWindowExW(0, cls.lpszClassName, L"", WS_POPUP,
                                  0, 0, 240, 80, GetDesktopWindow(), NULL,
                                  cls.hInstance, NULL);
    HWND header = parent ? CreateWindowExW(0, WC_HEADERW, NULL,
                                           WS_CHILD | HDS_BUTTONS, 0, 0, 200, 24,
                                           parent, NULL, cls.hInstance, NULL) : NULL;
    CHECK(parent && header);
    if (header) {
        HDITEMW item = {.mask = HDI_WIDTH | HDI_TEXT, .cxy = 100, .pszText = L"Column"};
        CHECK(SendMessageW(header, HDM_INSERTITEMW, 0, (LPARAM)&item) == 0);
        header_click_ansi = header_click_wide = 0;
        SendMessageW(header, HDM_SETUNICODEFORMAT, FALSE, 0);
        SendMessageW(header, WM_LBUTTONDOWN, 0, MAKELPARAM(20, 10));
        SendMessageW(header, WM_LBUTTONUP, 0, MAKELPARAM(20, 10));
        CHECK(header_click_ansi == 1 && header_click_wide == 0);
        SendMessageW(header, HDM_SETUNICODEFORMAT, TRUE, 0);
        SendMessageW(header, WM_LBUTTONDOWN, 0, MAKELPARAM(20, 10));
        SendMessageW(header, WM_LBUTTONUP, 0, MAKELPARAM(20, 10));
        CHECK(header_click_ansi == 1 && header_click_wide == 1);
        SendMessageW(header, HDM_SETUNICODEFORMAT, FALSE, 0);
        HDITEMA update = {.mask = HDI_WIDTH | HDI_TEXT, .cxy = 110, .pszText = "Column A"};
        header_changing_ansi = header_changed_ansi = 0;
        CHECK(SendMessageW(header, HDM_SETITEMA, 0, (LPARAM)&update));
        HDITEMW actual = {.mask = HDI_WIDTH};
        CHECK(SendMessageW(header, HDM_GETITEMW, 0, (LPARAM)&actual) && actual.cxy == 123);
        CHECK(header_changing_ansi == 1 && header_changed_ansi == 1);
        WCHAR actual_text[32] = {0};
        actual = (HDITEMW){.mask = HDI_TEXT, .pszText = actual_text,
                           .cchTextMax = ARRAYSIZE(actual_text)};
        CHECK(SendMessageW(header, HDM_GETITEMW, 0, (LPARAM)&actual) &&
              !lstrcmpW(actual_text, L"Renamed"));
        CHAR actual_ansi_text[5] = {'x', 'x', 'x', 'x', 'x'};
        HDITEMA actual_ansi = {.mask = HDI_WIDTH | HDI_TEXT, .pszText = actual_ansi_text,
                               .cchTextMax = ARRAYSIZE(actual_ansi_text)};
        CHECK(SendMessageW(header, HDM_GETITEMA, 0, (LPARAM)&actual_ansi) &&
              actual_ansi.cxy == 123 && !lstrcmpA(actual_ansi_text, "Rena") &&
              actual_ansi_text[4] == 0);
        DestroyWindow(header);
    }
    if (parent) DestroyWindow(parent);
    UnregisterClassW(cls.lpszClassName, cls.hInstance);
    FreeLibrary(comctl);
}

static void comboex_unicode_format(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    HWND combo = CreateWindowExW(0, WC_COMBOBOXEXW, NULL, WS_CHILD | CBS_DROPDOWN,
                                 0, 0, 220, 100, GetDesktopWindow(), NULL,
                                 GetModuleHandleW(NULL), NULL);
    CHECK(combo != NULL);
    if (combo) {
        CHECK(SendMessageW(combo, CBEM_GETUNICODEFORMAT, 0, 0));
        CHECK(SendMessageW(combo, CBEM_SETUNICODEFORMAT, FALSE, 0));
        CHECK(!SendMessageW(combo, CBEM_GETUNICODEFORMAT, 0, 0));
        CHECK(!SendMessageW(combo, CBEM_SETUNICODEFORMAT, TRUE, 0));
        CHECK(SendMessageW(combo, CBEM_GETUNICODEFORMAT, 0, 0));
        DestroyWindow(combo);
    }
    FreeLibrary(comctl);
}

static int comboex_ansi_display, comboex_ansi_insert, comboex_ansi_delete, comboex_ansi_end;
static LRESULT CALLBACK comboex_test_parent(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp;
    if (msg == WM_NOTIFY && lp) {
        NMHDR *header = (NMHDR *)lp;
        if (header->code == CBEN_GETDISPINFOA) {
            NMCOMBOBOXEXA *notify = (NMCOMBOBOXEXA *)lp;
            comboex_ansi_display++;
            if ((notify->ceItem.mask & CBEIF_TEXT) && notify->ceItem.pszText &&
                notify->ceItem.cchTextMax > 0)
                lstrcpynA(notify->ceItem.pszText, "ANSI callback", notify->ceItem.cchTextMax);
            return 0;
        }
        if (header->code == CBEN_INSERTITEM) {
            comboex_ansi_insert += ((NMCOMBOBOXEXA *)lp)->ceItem.iItem == 0;
            return 0;
        }
        if (header->code == CBEN_DELETEITEM) {
            comboex_ansi_delete += ((NMCOMBOBOXEXA *)lp)->ceItem.iItem == 0;
            return 0;
        }
        if (header->code == CBEN_ENDEDITA) {
            NMCBEENDEDITA *notify = (NMCBEENDEDITA *)lp;
            comboex_ansi_end += notify->iWhy == CBENF_RETURN;
            return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void comboex_ansi_notifications(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void (WINAPI *InitCommonControlsFn)(void);
    InitCommonControlsFn init = comctl ? (InitCommonControlsFn)GetProcAddress(comctl, "InitCommonControls") : NULL;
    CHECK(init != NULL);
    if (!init) { if (comctl) FreeLibrary(comctl); return; }
    init();
    WNDCLASSW cls = {0};
    cls.lpfnWndProc = comboex_test_parent;
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpszClassName = L"dlltest_comboex_parent";
    RegisterClassW(&cls);
    HWND parent = CreateWindowExW(0, cls.lpszClassName, L"", WS_POPUP,
                                  0, 0, 240, 100, GetDesktopWindow(), NULL,
                                  cls.hInstance, NULL);
    HWND combo = parent ? CreateWindowExW(0, WC_COMBOBOXEXW, NULL,
                                          WS_CHILD | CBS_DROPDOWN, 0, 0, 220, 100,
                                          parent, NULL, cls.hInstance, NULL) : NULL;
    CHECK(parent && combo);
    if (combo) {
        comboex_ansi_display = comboex_ansi_insert = comboex_ansi_delete = comboex_ansi_end = 0;
        SendMessageW(combo, CBEM_SETUNICODEFORMAT, FALSE, 0);
        COMBOBOXEXITEMW item = { .mask = CBEIF_TEXT, .iItem = 0, .pszText = LPSTR_TEXTCALLBACKW };
        CHECK(SendMessageW(combo, CBEM_INSERTITEMW, 0, (LPARAM)&item) == 0);
        CHECK(comboex_ansi_display == 1 && comboex_ansi_insert == 1);
        HWND child = (HWND)SendMessageW(combo, CBEM_GETCOMBOCONTROL, 0, 0);
        WCHAR caption[64] = {0};
        CHECK(child && SendMessageW(child, CB_GETLBTEXT, 0, (LPARAM)caption) > 0 &&
              !lstrcmpW(caption, L"ANSI callback"));
        HWND edit = (HWND)SendMessageW(combo, CBEM_GETEDITCONTROL, 0, 0);
        CHECK(edit != NULL);
        if (edit) {
            SendMessageW(edit, WM_SETFOCUS, 0, 0);
            SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
        }
        CHECK(comboex_ansi_end == 1);
        CHECK(SendMessageW(combo, CBEM_DELETEITEM, 0, 0) == 0 && comboex_ansi_delete == 1);
        DestroyWindow(combo);
    }
    if (parent) DestroyWindow(parent);
    UnregisterClassW(cls.lpszClassName, cls.hInstance);
    FreeLibrary(comctl);
}

static void shell_item_enum_pointers(void)
{
    typedef void * (WINAPI *CreatePidlFn)(LPCWSTR);
    typedef void (WINAPI *FreePidlFn)(void *);
    typedef HRESULT (WINAPI *CreateArrayFn)(UINT, const void **, void **);
    HMODULE shell = LoadLibraryA("shell32.dll");
    CreatePidlFn create_pidl = shell ? (CreatePidlFn)GetProcAddress(shell, "ILCreateFromPathW") : NULL;
    FreePidlFn free_pidl = shell ? (FreePidlFn)GetProcAddress(shell, "ILFree") : NULL;
    CreateArrayFn create_array = shell ? (CreateArrayFn)GetProcAddress(shell, "SHCreateShellItemArrayFromIDLists") : NULL;
    CHECK(create_pidl && free_pidl && create_array);
    if (!create_pidl || !free_pidl || !create_array) { if (shell) FreeLibrary(shell); return; }
    void *pidl = create_pidl(L"C:\\Documents");
    CHECK(pidl != NULL);
    if (!pidl) { FreeLibrary(shell); return; }
    const void *pidls[] = { pidl };
    void *array = NULL;
    CHECK(create_array(1, pidls, &array) == S_OK && array != NULL);
    free_pidl(pidl);
    if (array) {
        typedef HRESULT (STDMETHODCALLTYPE *GetEnumFn)(void *, void **);
        typedef HRESULT (STDMETHODCALLTYPE *NextFn)(void *, ULONG, void **, ULONG *);
        void *enumerator = NULL;
        CHECK(((GetEnumFn)(*(void ***)array)[9])(array, &enumerator) == S_OK && enumerator != NULL);
        if (enumerator) {
            NextFn next = (NextFn)(*(void ***)enumerator)[3];
            void *items[2] = {0};
            ULONG fetched = 0;
            CHECK(next(enumerator, 1, NULL, &fetched) == E_POINTER);
            CHECK(next(enumerator, 2, items, NULL) == E_POINTER);
            void *item = NULL;
            CHECK(next(enumerator, 1, &item, NULL) == S_OK && item != NULL);
            if (item) ((ULONG (STDMETHODCALLTYPE *)(void *))(*(void ***)item)[2])(item);
            ((ULONG (STDMETHODCALLTYPE *)(void *))(*(void ***)enumerator)[2])(enumerator);
        }
        ((ULONG (STDMETHODCALLTYPE *)(void *))(*(void ***)array)[2])(array);
    }
    FreeLibrary(shell);
}

static void taskbar_initialization_contract(void)
{
    static const GUID clsid_taskbar = { 0x56FDF344, 0xFD6D, 0x11D0, { 0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90 } };
    static const GUID iid_taskbar = { 0x56FDF342, 0xFD6D, 0x11D0, { 0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90 } };
    HRESULT init = CoInitialize(NULL);
    CHECK(SUCCEEDED(init));
    if (FAILED(init)) return;
    void *taskbar = NULL;
    HRESULT hr = CoCreateInstance(&clsid_taskbar, NULL, CLSCTX_INPROC_SERVER, &iid_taskbar, &taskbar);
    CHECK(hr == S_OK && taskbar != NULL);
    if (taskbar) {
        HRESULT (STDMETHODCALLTYPE *method1)(void *) = (void *)((void ***)taskbar)[0][3];
        HRESULT (STDMETHODCALLTYPE *method2)(void *, HWND) = (void *)((void ***)taskbar)[0][4];
        CHECK(method2(taskbar, GetDesktopWindow()) == E_FAIL);
        CHECK(method1(taskbar) == S_OK);
        CHECK(method2(taskbar, GetDesktopWindow()) == S_OK);
        ((ULONG (STDMETHODCALLTYPE *)(void *))((void ***)taskbar)[0][2])(taskbar);
    }
    CoUninitialize();
}

static void get_char_width_contract(void)
{
    HDC dc = GetDC(GetDesktopWindow());
    CHECK(dc != NULL);
    if (!dc) return;
    int width = 0;
    CHECK(GetCharWidth32W(dc, L'A', L'A', &width));
    CHECK(!GetCharWidth32W(dc, L'A', L'A', NULL));
    CHECK(!GetCharWidth32W(dc, L'B', L'A', &width));
    POINT points[4] = {{0, 0}, {1, 1}, {2, 1}, {3, 0}};
    CHECK(!PolyBezier(dc, NULL, 4));
    CHECK(!PolyBezier(dc, points, 3));
    CHECK(!PolyBezierTo(dc, NULL, 3));
    CHECK(!PolyBezierTo(dc, points, 4));
    ReleaseDC(GetDesktopWindow(), dc);

    RGNDATA malformed = {0};
    malformed.rdh.dwSize = sizeof(RGNDATAHEADER) + sizeof(RECT);
    malformed.rdh.nCount = 1;
    CHECK(ExtCreateRegion(NULL, sizeof(RGNDATAHEADER), &malformed) == NULL);
}

static void extended_key_mapping(void)
{
    UINT right_control = MapVirtualKeyExW(VK_RCONTROL, MAPVK_VK_TO_VSC_EX, NULL);
    CHECK((right_control & 0xFFFF) == 0xE01D);
    CHECK(MapVirtualKeyExW(0xE01D, MAPVK_VSC_TO_VK_EX, NULL) == VK_RCONTROL);
    UINT right_alt = MapVirtualKeyExW(VK_RMENU, MAPVK_VK_TO_VSC_EX, NULL);
    CHECK((right_alt & 0xFFFF) == 0xE038);
    CHECK(MapVirtualKeyExW(0xE038, MAPVK_VSC_TO_VK_EX, NULL) == VK_RMENU);
}

static void monitor_info_contract(void)
{
    HMONITOR monitor = MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY);
    CHECK(monitor != NULL);
    if (!monitor) return;

    MONITORINFO info = {.cbSize = sizeof(info)};
    CHECK(GetMonitorInfoW(monitor, &info));
    info.cbSize = sizeof(info);
    CHECK(GetMonitorInfoA(monitor, &info));

    MONITORINFOEXW wide = {.cbSize = sizeof(wide)};
    CHECK(GetMonitorInfoW(monitor, &wide));
    MONITORINFOEXA ansi = {.cbSize = sizeof(ansi)};
    CHECK(GetMonitorInfoA(monitor, &ansi));

    memset(&info, 0xA5, sizeof(info));
    info.cbSize = sizeof(info) - 1;
    MONITORINFO before = info;
    CHECK(!GetMonitorInfoW(monitor, &info) && !memcmp(&info, &before, sizeof(info)));
    info.cbSize = sizeof(info) + 1;
    before = info;
    CHECK(!GetMonitorInfoW(monitor, &info) && !memcmp(&info, &before, sizeof(info)));

    memset(&info, 0x5A, sizeof(info));
    info.cbSize = sizeof(info) - 1;
    before = info;
    CHECK(!GetMonitorInfoA(monitor, &info) && !memcmp(&info, &before, sizeof(info)));
    info.cbSize = sizeof(info) + 1;
    before = info;
    CHECK(!GetMonitorInfoA(monitor, &info) && !memcmp(&info, &before, sizeof(info)));
}

static void dsa_set_index_contract(void)
{
    HMODULE comctl = LoadLibraryA("comctl32.dll");
    typedef void * (WINAPI *CreateFn)(int, int);
    typedef int (WINAPI *InsertFn)(void *, int, const void *);
    typedef BOOL (WINAPI *SetFn)(void *, int, const void *);
    typedef BOOL (WINAPI *DestroyFn)(void *);
    CreateFn create = comctl ? (CreateFn)GetProcAddress(comctl, "DSA_Create") : NULL;
    InsertFn insert = comctl ? (InsertFn)GetProcAddress(comctl, "DSA_InsertItem") : NULL;
    SetFn set = comctl ? (SetFn)GetProcAddress(comctl, "DSA_SetItem") : NULL;
    DestroyFn destroy = comctl ? (DestroyFn)GetProcAddress(comctl, "DSA_Destroy") : NULL;
    CHECK(create && insert && set && destroy);
    if (!create || !insert || !set || !destroy) { if (comctl) FreeLibrary(comctl); return; }
    void *array = create(sizeof(DWORD), 2);
    CHECK(array != NULL);
    if (array) {
        DWORD first = 10, replacement = 20;
        CHECK(!set(array, 0, &replacement));
        CHECK(insert(array, 0, &first) == 0);
        CHECK(set(array, 0, &replacement));
        CHECK(!set(array, 1, &first));
        destroy(array);
    }
    FreeLibrary(comctl);
}

typedef struct TestPropertyStore TestPropertyStore;
typedef struct {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(TestPropertyStore *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(TestPropertyStore *);
    ULONG (STDMETHODCALLTYPE *Release)(TestPropertyStore *);
    HRESULT (STDMETHODCALLTYPE *GetCount)(TestPropertyStore *, DWORD *);
    HRESULT (STDMETHODCALLTYPE *GetAt)(TestPropertyStore *, DWORD, PROPERTYKEY *);
    HRESULT (STDMETHODCALLTYPE *GetValue)(TestPropertyStore *, const PROPERTYKEY *, PROPVARIANT *);
    HRESULT (STDMETHODCALLTYPE *SetValue)(TestPropertyStore *, const PROPERTYKEY *, const PROPVARIANT *);
    HRESULT (STDMETHODCALLTYPE *Commit)(TestPropertyStore *);
    HRESULT (STDMETHODCALLTYPE *GetState)(TestPropertyStore *, const PROPERTYKEY *, int *);
    HRESULT (STDMETHODCALLTYPE *GetValueAndState)(TestPropertyStore *, const PROPERTYKEY *, PROPVARIANT *, int *);
    HRESULT (STDMETHODCALLTYPE *SetState)(TestPropertyStore *, const PROPERTYKEY *, int);
    HRESULT (STDMETHODCALLTYPE *SetValueAndState)(TestPropertyStore *, const PROPERTYKEY *, const PROPVARIANT *, int);
} TestPropertyStoreVtbl;
struct TestPropertyStore { const TestPropertyStoreVtbl *lpVtbl; };

static void property_store(void)
{
    static const GUID iid_store = { 0x886d8eeb, 0x8cf2, 0x4446, { 0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99 } };
    static const GUID iid_cache = { 0x3017056d, 0x9a91, 0x4e90, { 0x93, 0x7d, 0x74, 0x6c, 0x72, 0xab, 0xbf, 0x4f } };
    typedef HRESULT (WINAPI *CreateStoreFn)(REFIID, void **);
    HMODULE propsys = LoadLibraryA("propsys.dll");
    CreateStoreFn create = propsys ? (CreateStoreFn)GetProcAddress(propsys, "PSCreateMemoryPropertyStore") : NULL;
    CHECK(create != NULL);
    if (!create) { if (propsys) FreeLibrary(propsys); return; }
    TestPropertyStore *store = NULL;
    CHECK(create(&iid_store, (void **)&store) == S_OK && store != NULL);
    if (!store) { FreeLibrary(propsys); return; }

    PROPERTYKEY key = { { 0x70e2d563, 0x8f11, 0x4d83, { 0x92, 0x31, 0x55, 0xa2, 0x41, 0x4c, 0x73, 0x10 } }, 17 };
    PROPVARIANT value = { .vt = VT_UI4, .ulVal = 0x1234abcd };
    CHECK(store->lpVtbl->SetValue(store, &key, &value) == S_OK);
    CHECK(store->lpVtbl->Commit(store) == S_OK);
    DWORD count = 0;
    PROPERTYKEY actual = {0};
    PROPVARIANT read = {0};
    CHECK(store->lpVtbl->GetCount(store, &count) == S_OK && count == 1);
    CHECK(store->lpVtbl->GetAt(store, 0, &actual) == S_OK &&
          actual.pid == key.pid && IsEqualGUID(&actual.fmtid, &key.fmtid));
    CHECK(store->lpVtbl->GetValue(store, &key, &read) == S_OK &&
          read.vt == VT_UI4 && read.ulVal == value.ulVal);
    PROPERTYKEY missing_key = key;
    ++missing_key.pid;
    PROPVARIANT absent = {0};
    CHECK(store->lpVtbl->GetValue(store, &missing_key, &absent) == S_OK && absent.vt == VT_EMPTY);

    TestPropertyStore *cache = NULL;
    CHECK(store->lpVtbl->QueryInterface(store, &iid_cache, (void **)&cache) == S_OK && cache);
    if (cache) {
        int state = -1;
        PROPVARIANT cached = {0};
        CHECK(cache->lpVtbl->SetValueAndState(cache, &key, &value, 2) == S_OK);
        CHECK(cache->lpVtbl->GetState(cache, &key, &state) == S_OK && state == 2);
        CHECK(cache->lpVtbl->GetValueAndState(cache, &key, &cached, &state) == S_OK &&
              state == 2 && cached.vt == VT_UI4 && cached.ulVal == value.ulVal);
        state = -1;
        CHECK(cache->lpVtbl->GetState(cache, &missing_key, &state) == E_INVALIDARG && state == -1);
        PROPVARIANT missing_cached = {0};
        CHECK(cache->lpVtbl->GetValueAndState(cache, &missing_key, &missing_cached, &state) == E_INVALIDARG);
        CHECK(cache->lpVtbl->SetState(cache, &key, 3 /* PSC_READONLY */) == S_OK);
        CHECK(store->lpVtbl->SetValue(store, &key, &value) == E_ACCESSDENIED);
        cache->lpVtbl->Release(cache);
    }
    store->lpVtbl->Release(store);
    FreeLibrary(propsys);
}

static void shell_file_property_store(void)
{
    static const GUID iid_store = { 0x886d8eeb, 0x8cf2, 0x4446, { 0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99 } };
    const WCHAR folder[] = L"C:\\Tests";
    BOOL folder_created = CreateDirectoryW(folder, NULL);
    CHECK(folder_created || GetLastError() == ERROR_ALREADY_EXISTS);
    WCHAR path[MAX_PATH];
    swprintf(path, ARRAYSIZE(path), L"%ls\\property-%lu-%lu.txt", folder,
             GetCurrentProcessId(), GetTickCount());
    BOOL created = write_shell_test_file(path, "property store fixture");
    CHECK(created);
    if (!created) goto cleanup;

    IPropertyStore *store = NULL;
    CHECK(SHGetPropertyStoreFromParsingName(path, NULL, GPS_DEFAULT, &iid_store,
                                            (void **)&store) == S_OK && store != NULL);
    if (!store) goto cleanup;

    PROPVARIANT value = {0};
    CHECK(store->lpVtbl->GetValue(store, &PKEY_ItemNameDisplay, &value) == S_OK &&
          value.vt == VT_LPWSTR && !lstrcmpW(value.pwszVal, wcsrchr(path, L'\\') + 1));
    PropVariantClear(&value);
    CHECK(store->lpVtbl->GetValue(store, &PKEY_ItemPathDisplay, &value) == S_OK &&
          value.vt == VT_LPWSTR && !lstrcmpiW(value.pwszVal, path));
    PropVariantClear(&value);
    CHECK(store->lpVtbl->GetValue(store, &PKEY_ItemTypeText, &value) == S_OK &&
          value.vt == VT_LPWSTR && !lstrcmpW(value.pwszVal, L"Text Document"));
    PropVariantClear(&value);
    CHECK(store->lpVtbl->GetValue(store, &PKEY_Size, &value) == S_OK &&
          value.vt == VT_UI8 && value.uhVal.QuadPart == strlen("property store fixture"));
    PropVariantClear(&value);
    CHECK(store->lpVtbl->GetValue(store, &PKEY_DateModified, &value) == S_OK &&
          value.vt == VT_FILETIME &&
          value.hVal.QuadPart != 0);
    PropVariantClear(&value);
    CHECK(store->lpVtbl->GetValue(store, &PKEY_Attributes, &value) == S_OK &&
          value.vt == VT_UI4 && !(value.ulVal & FILE_ATTRIBUTE_DIRECTORY));
    PropVariantClear(&value);
    value.vt = VT_UI8;
    value.uhVal.QuadPart = 1;
    CHECK(store->lpVtbl->SetValue(store, &PKEY_Size, &value) == E_ACCESSDENIED);
    PropVariantClear(&value);
    CHECK(store->lpVtbl->GetValue(store, &PKEY_Size, &value) == S_OK &&
          value.vt == VT_UI8 && value.uhVal.QuadPart == strlen("property store fixture"));
    PropVariantClear(&value);
    IPropertyStoreCache *cache = NULL;
    CHECK(store->lpVtbl->QueryInterface(store, &IID_IPropertyStoreCache,
                                        (void **)&cache) == S_OK && cache != NULL);
    if (cache) {
        PSC_STATE state = PSC_NORMAL;
        CHECK(cache->lpVtbl->GetState(cache, &PKEY_Size, &state) == S_OK &&
              state == PSC_READONLY);
        cache->lpVtbl->Release(cache);
    }
    store->lpVtbl->Release(store);

    store = NULL;
    CHECK(SHGetPropertyStoreFromParsingName(L"C:\\Tests\\does-not-exist.txt", NULL,
        GPS_DEFAULT, &iid_store, (void **)&store) == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
    CHECK(store == NULL);
    CHECK(SHGetPropertyStoreFromParsingName(path, NULL, GPS_READWRITE,
        &iid_store, (void **)&store) == E_NOTIMPL);
    CHECK(store == NULL);
cleanup:
    if (created) DeleteFileW(path);
    if (folder_created) RemoveDirectoryW(folder);
}

static void clipboard_contract(void)
{
    SetLastError(0);
    CHECK(SetClipboardData(CF_TEXT, NULL) == NULL);
    CHECK(GetLastError() == 1418 /* ERROR_CLIPBOARD_NOT_OPEN */);
}

static void ole_format_enumerator(void)
{
    HRESULT ole_init = OleInitialize(NULL);
    CHECK(SUCCEEDED(ole_init));
    if (FAILED(ole_init)) return;
    BOOL opened = OpenClipboard(NULL);
    CHECK(opened);
    if (!opened) { OleUninitialize(); return; }
    if (!IsClipboardFormatAvailable(CF_TEXT)) {
        HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, 2);
        char *text = data ? GlobalLock(data) : NULL;
        if (text) { text[0] = 'x'; text[1] = 0; GlobalUnlock(data); }
        BOOL stored = data && text && EmptyClipboard() && SetClipboardData(CF_TEXT, data);
        CHECK(stored);
        if (!stored && data) GlobalFree(data);
    }
    CloseClipboard();
    IDataObject *object = NULL;
    CHECK(OleGetClipboard(&object) == S_OK && object != NULL);
    if (!object) { OleUninitialize(); return; }
    IEnumFORMATETC *formats = NULL;
    CHECK(object->lpVtbl->EnumFormatEtc(object, DATADIR_GET, &formats) == S_OK && formats != NULL);
    object->lpVtbl->Release(object);
    if (formats) {
        ULONG fetched = 0;
        FORMATETC values[2] = {0};
        CHECK(formats->lpVtbl->Next(formats, 1, NULL, &fetched) == E_POINTER);
        CHECK(formats->lpVtbl->Next(formats, 2, values, NULL) == E_POINTER);
        CHECK(formats->lpVtbl->Next(formats, 1, values, NULL) == S_OK);
        CHECK(formats->lpVtbl->Clone(formats, NULL) == E_POINTER);
        formats->lpVtbl->Release(formats);
    }
    OleUninitialize();
}

static void shell_image_list_selector(void)
{
    static const GUID unsupported = { 0x7d2a3e64, 0x9d87, 0x4c18, { 0xb9, 0x6a, 0x04, 0x42, 0x92, 0x11, 0x7e, 0x03 } };
    typedef HRESULT (WINAPI *GetImageListFn)(int, REFIID, void **);
    HMODULE shell = LoadLibraryA("shell32.dll");
    GetImageListFn get_list = shell ? (GetImageListFn)GetProcAddress(shell, "SHGetImageList") : NULL;
    CHECK(get_list != NULL);
    if (!get_list) { if (shell) FreeLibrary(shell); return; }
    CHECK(get_list(0, &unsupported, NULL) == E_POINTER);
    void *list = (void *)1;
    CHECK(get_list(-1, &unsupported, &list) == E_INVALIDARG && list == NULL);
    list = (void *)1;
    CHECK(get_list(5, &unsupported, &list) == E_INVALIDARG && list == NULL);
    CHECK(get_list(0, &unsupported, &list) == E_NOINTERFACE && list == NULL);
    FreeLibrary(shell);
}

static void shell_stock_icon_contract(void)
{
    SHSTOCKICONINFO info = { .cbSize = sizeof(info) };
    CHECK(SHGetStockIconInfo(SIID_FOLDER, SHGSI_ICON | SHGSI_SYSICONINDEX, &info) == S_OK);
    CHECK(info.hIcon != NULL && info.iSysImageIndex >= 0 && info.iIcon >= 0);
    CHECK(info.szPath[0] != 0);
    if (info.hIcon) DestroyIcon(info.hIcon);
    HICON extracted = ExtractIconW(NULL, info.szPath, (UINT)info.iIcon);
    CHECK(extracted != NULL);
    if (extracted) DestroyIcon(extracted);
    HICON large_icon = NULL, small_icon = NULL;
    CHECK(ExtractIconExW(info.szPath, info.iIcon, &large_icon, &small_icon, 1) == 1);
    CHECK(large_icon != NULL && small_icon != NULL);
    if (large_icon) DestroyIcon(large_icon);
    if (small_icon) DestroyIcon(small_icon);
    CHECK(ExtractIconExW(info.szPath, -1, NULL, NULL, 0) > 0);
    char icon_path_a[MAX_PATH];
    CHECK(WideCharToMultiByte(CP_ACP, 0, info.szPath, -1, icon_path_a,
                              sizeof(icon_path_a), NULL, NULL) > 0);
    large_icon = small_icon = NULL;
    CHECK(ExtractIconExA(icon_path_a, info.iIcon, &large_icon, &small_icon, 1) == 1);
    CHECK(large_icon != NULL && small_icon != NULL);
    if (large_icon) DestroyIcon(large_icon);
    if (small_icon) DestroyIcon(small_icon);
    large_icon = (HICON)(ULONG_PTR)1;
    small_icon = (HICON)(ULONG_PTR)1;
    CHECK(ExtractIconExW(L"unsupported.dll", 0, &large_icon, &small_icon, 1) == 0);
    CHECK(large_icon == NULL && small_icon == NULL);

    info = (SHSTOCKICONINFO){ .cbSize = sizeof(info) };
    CHECK(SHGetStockIconInfo(SIID_DRIVEFIXED, SHGSI_SYSICONINDEX | SHGSI_SMALLICON, &info) == S_OK);
    CHECK(info.iSysImageIndex >= 0 && info.hIcon == NULL);
    info = (SHSTOCKICONINFO){ .cbSize = sizeof(info) };
    CHECK(SHGetStockIconInfo(SIID_DESKTOPPC, SHGSI_ICON, &info) == S_OK && info.hIcon != NULL);
    if (info.hIcon) DestroyIcon(info.hIcon);
    info = (SHSTOCKICONINFO){ .cbSize = sizeof(info) };
    CHECK(SHGetStockIconInfo(SIID_DELETE, SHGSI_ICON, &info) == S_OK && info.hIcon != NULL);
    if (info.hIcon) DestroyIcon(info.hIcon);
    info = (SHSTOCKICONINFO){ .cbSize = sizeof(info) };
    CHECK(SHGetStockIconInfo(SIID_RECYCLER, SHGSI_ICON, &info) == S_OK && info.hIcon != NULL);
    if (info.hIcon) DestroyIcon(info.hIcon);

    /* Explorer's quick-access, command-end and footer glyphs are public
     * Shell stock icons too; keep their full ID range backed by image-list
     * entries so other native apps can consume them through Shell32. */
    static const SHSTOCKICONID explorer_icons[] = {
        SIID_NOVA_VIEW_LIST, SIID_NOVA_VIEW_DETAILS, SIID_NOVA_MORE,
        SIID_NOVA_MENU, SIID_NOVA_DOWNLOAD, SIID_NOVA_DOCUMENT,
        SIID_NOVA_PICTURE, SIID_NOVA_PLUS, SIID_NOVA_CUT,
        SIID_NOVA_COPY, SIID_NOVA_PASTE, SIID_NOVA_SEARCH,
    };
    for (unsigned i = 0; i < ARRAYSIZE(explorer_icons); ++i) {
        info = (SHSTOCKICONINFO){ .cbSize = sizeof(info) };
        HRESULT result = SHGetStockIconInfo(explorer_icons[i],
                                             SHGSI_ICON | SHGSI_SMALLICON, &info);
        CHECK(result == S_OK && info.hIcon != NULL && info.iSysImageIndex >= 0);
        if (info.hIcon) DestroyIcon(info.hIcon);
    }

    info = (SHSTOCKICONINFO){ .cbSize = sizeof(info) - 1 };
    CHECK(SHGetStockIconInfo(SIID_FOLDER, SHGSI_ICON, &info) == E_INVALIDARG);
    CHECK(SHGetStockIconInfo(SIID_FOLDER, SHGSI_ICON, NULL) == E_POINTER);
    info = (SHSTOCKICONINFO){ .cbSize = sizeof(info) };
    CHECK(SHGetStockIconInfo(SIID_INVALID, SHGSI_ICON, &info) == E_INVALIDARG);
    CHECK(SHGetStockIconInfo(SIID_MAX_ICONS, SHGSI_ICON, &info) == E_INVALIDARG);
    CHECK(SHGetStockIconInfo(SIID_FOLDER, 0x80000000u, &info) == E_INVALIDARG);
}

static void shell_recycle_bin_contract(void)
{
    WCHAR root[MAX_PATH], profile[MAX_PATH], source[MAX_PATH], from[MAX_PATH + 2] = {0};
    WCHAR restored_dir[MAX_PATH] = {0}, restored_path[MAX_PATH] = {0};
    WCHAR entry_id[SHELL32_RECYCLE_ID_CAP] = {0};
    WCHAR display_name[MAX_PATH] = {0}, original_path[MAX_PATH] = {0}, payload[MAX_PATH] = {0};
    swprintf(root, MAX_PATH, L"C:\\Temp\\dlltest-recycle-%lu", GetCurrentProcessId());
    swprintf(profile, MAX_PATH, L"%ls\\profile", root);
    swprintf(source, MAX_PATH, L"%ls\\restore-me.txt", root);
    SHFILEOPSTRUCTW cleanup = {.wFunc = FO_DELETE, .pFrom = root,
                               .fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI};
    SHFileOperationW(&cleanup);
    BOOL fixture = CreateDirectoryW(root, NULL) && CreateDirectoryW(profile, NULL) &&
                   write_shell_test_file(source, "recycle fixture");
    CHECK(fixture);
    if (!fixture) goto cleanup_fixture;

    WCHAR previous_local[MAX_PATH] = {0};
    DWORD previous_length = GetEnvironmentVariableW(L"LOCALAPPDATA", previous_local,
                                                      ARRAYSIZE(previous_local));
    BOOL had_previous = previous_length && previous_length < ARRAYSIZE(previous_local);
    if (!SetEnvironmentVariableW(L"LOCALAPPDATA", profile)) {
        CHECK(FALSE);
        goto cleanup_fixture;
    }

    lstrcpyW(from, source);
    SHFILEOPSTRUCTW recycle = {.wFunc = FO_DELETE, .pFrom = from,
                               .fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI};
    CHECK(SHFileOperationW(&recycle) == 0 && !recycle.fAnyOperationsAborted &&
          GetFileAttributesW(source) == INVALID_FILE_ATTRIBUTES);

    ULONGLONG item_bytes = 0;
    DWORD item_attributes = 0;
    CHECK(Shell32RecycleQuery(L"C:\\", FALSE, 0, entry_id, display_name, original_path,
                              &item_bytes, &item_attributes) == S_OK &&
          !lstrcmpW(display_name, L"restore-me.txt") && !lstrcmpW(original_path, source) &&
          item_bytes == sizeof("recycle fixture") - 1 &&
          !(item_attributes & FILE_ATTRIBUTE_DIRECTORY));
    CHECK(Shell32RecyclePayloadPath(entry_id, payload) == S_OK &&
          GetFileAttributesW(payload) != INVALID_FILE_ATTRIBUTES);
    CHECK(Shell32RecyclePayloadPath(L"invalid", payload) == E_INVALIDARG);
    WCHAR restore_entry_id[40];
    lstrcpynW(restore_entry_id, entry_id, ARRAYSIZE(restore_entry_id));
    CHECK(Shell32RecycleQuery(L"C:\\", FALSE, 1, entry_id, display_name, original_path,
                              &item_bytes, &item_attributes) == HRESULT_FROM_WIN32(ERROR_NO_MORE_FILES));
    swprintf(restored_dir, MAX_PATH, L"%ls\\restored", root);
    swprintf(restored_path, MAX_PATH, L"%ls\\restore-me.txt", restored_dir);
    BOOL restored_dir_created = CreateDirectoryW(restored_dir, NULL);
    DWORD restored_dir_attributes = GetFileAttributesW(restored_dir);
    if (!restored_dir_created || restored_dir_attributes == INVALID_FILE_ATTRIBUTES)
        printf("[TEST] restore override create=%u attrs=%08lx error=%lu\n", restored_dir_created,
               (unsigned long)restored_dir_attributes, (unsigned long)GetLastError());
    CHECK(restored_dir_created);
    HRESULT restore_result = Shell32RecycleRestore(restore_entry_id, restored_dir);
    DWORD restore_error = GetLastError();
    BOOL restore_matches = shell_test_file_matches(restored_path, "recycle fixture");
    if (restore_result != S_OK || !restore_matches)
        printf("[TEST] recycle restore hr=%08lx file=%u override=%08lx error=%lu\n",
               (unsigned long)restore_result, restore_matches,
               (unsigned long)restored_dir_attributes, (unsigned long)restore_error);
    CHECK(restore_result == S_OK && restore_matches);

    SHQUERYRBINFO info = { .cbSize = sizeof(info) };
    HRESULT query_result = SHQueryRecycleBinW(L"C:\\Windows\\System32", &info);
    if (query_result != S_OK || info.i64NumItems || info.i64Size)
        printf("[TEST] recycle query after restore hr=%08lx items=%llu size=%llu error=%lu\n",
               (unsigned long)query_result, (unsigned long long)info.i64NumItems,
               (unsigned long long)info.i64Size, (unsigned long)GetLastError());
    CHECK(query_result == S_OK &&
          info.i64NumItems == 0 && info.i64Size == 0);

    WCHAR collision_source[MAX_PATH], collision_from[MAX_PATH + 2] = {0};
    WCHAR collision_id[SHELL32_RECYCLE_ID_CAP] = {0};
    WCHAR collision_name[MAX_PATH] = {0}, collision_original[MAX_PATH] = {0};
    ULONGLONG collision_bytes = 0;
    DWORD collision_attributes = 0;
    swprintf(collision_source, MAX_PATH, L"%ls\\collision.txt", root);
    BOOL collision_fixture = write_shell_test_file(collision_source, "recycled original");
    CHECK(collision_fixture);
    lstrcpynW(collision_from, collision_source, ARRAYSIZE(collision_from));
    recycle.pFrom = collision_from;
    CHECK(SHFileOperationW(&recycle) == 0 && !recycle.fAnyOperationsAborted &&
          GetFileAttributesW(collision_source) == INVALID_FILE_ATTRIBUTES);
    CHECK(Shell32RecycleQuery(L"C:\\", FALSE, 0, collision_id, collision_name,
                              collision_original, &collision_bytes,
                              &collision_attributes) == S_OK &&
          !lstrcmpW(collision_original, collision_source));
    BOOL replacement_written = write_shell_test_file(collision_source, "existing replacement");
    CHECK(replacement_written);
    WCHAR collision_renamed[MAX_PATH];
    swprintf(collision_renamed, MAX_PATH, L"%ls\\collision (2).txt", root);
    HRESULT collision_restore = Shell32RecycleRestore(collision_id, NULL);
    CHECK(collision_restore == S_OK &&
          shell_test_file_matches(collision_source, "existing replacement") &&
          shell_test_file_matches(collision_renamed, "recycled original"));
    info = (SHQUERYRBINFO){ .cbSize = sizeof(info) };
    CHECK(SHQueryRecycleBinW(L"C:\\", &info) == S_OK && info.i64NumItems == 0);
    CHECK(DeleteFileW(collision_source));
    CHECK(DeleteFileW(collision_renamed));

    WCHAR empty_source[MAX_PATH], empty_from[MAX_PATH + 2] = {0};
    swprintf(empty_source, MAX_PATH, L"%ls\\empty-me.txt", root);
    BOOL empty_fixture = write_shell_test_file(empty_source, "empty fixture");
    CHECK(empty_fixture);
    lstrcpyW(empty_from, empty_source);
    recycle.pFrom = empty_from;
    CHECK(SHFileOperationW(&recycle) == 0 && !recycle.fAnyOperationsAborted &&
          GetFileAttributesW(empty_source) == INVALID_FILE_ATTRIBUTES);
    info = (SHQUERYRBINFO){ .cbSize = sizeof(info) };
    CHECK(SHQueryRecycleBinW(L"C:\\Windows\\System32", &info) == S_OK &&
          info.i64NumItems == 1 && info.i64Size == sizeof("empty fixture") - 1);
    info = (SHQUERYRBINFO){ .cbSize = sizeof(info) };
    CHECK(SHQueryRecycleBinA("D:\\", &info) == S_OK && info.i64NumItems == 0 && info.i64Size == 0);
    CHECK(SHEmptyRecycleBinA(NULL, "D:\\", 0) == S_OK);
    info = (SHQUERYRBINFO){ .cbSize = sizeof(info) };
    CHECK(SHQueryRecycleBinW(NULL, &info) == S_OK && info.i64NumItems == 1);
    HRESULT empty_result = SHEmptyRecycleBinW(NULL, L"C:\\", SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI |
                                                                    SHERB_NOSOUND);
    if (empty_result != S_OK)
        printf("[TEST] recycle empty hr=%08lx error=%lu\n",
               (unsigned long)empty_result, (unsigned long)GetLastError());
    CHECK(empty_result == S_OK);
    info = (SHQUERYRBINFO){ .cbSize = sizeof(info) };
    CHECK(SHQueryRecycleBinW(NULL, &info) == S_OK && info.i64NumItems == 0 && info.i64Size == 0);

    CHECK(SetEnvironmentVariableW(L"LOCALAPPDATA", had_previous ? previous_local : NULL));
cleanup_fixture:
    cleanup = (SHFILEOPSTRUCTW){.wFunc = FO_DELETE, .pFrom = root,
                                .fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI};
    SHFileOperationW(&cleanup);

    CHECK(SHQueryRecycleBinA(NULL, NULL) == E_INVALIDARG);
    CHECK(SHQueryRecycleBinW(NULL, NULL) == E_INVALIDARG);
    info.cbSize = sizeof(info) - 1;
    CHECK(SHQueryRecycleBinA(NULL, &info) == E_INVALIDARG);
    CHECK(SHQueryRecycleBinW(NULL, &info) == E_INVALIDARG);

    CHECK(SHEmptyRecycleBinA(NULL, NULL, 0x80000000u) == E_INVALIDARG);
    CHECK(SHEmptyRecycleBinW(NULL, NULL, 0x80000000u) == E_INVALIDARG);
}

/* The public IShellFolder view of the virtual Recycle Bin: typed root PIDLs,
   enumeration, display names, and the same Restore/Empty verbs used by the UI. */
static void shell_recycle_namespace_contract(void)
{
    typedef HRESULT (WINAPI *GetDesktopFolderFn)(void **);
    typedef HRESULT (WINAPI *ParseDisplayNameFn)(LPCWSTR, void *, void **, DWORD, DWORD *);
    typedef HRESULT (WINAPI *BindToParentFn)(const void *, REFIID, void **, const void **);
    typedef HRESULT (WINAPI *BindToObjectFn)(void *, const void *, void *, REFIID, void **);
    typedef HRESULT (WINAPI *EnumObjectsFn)(void *, HWND, DWORD, void **);
    typedef HRESULT (WINAPI *NextFn)(void *, ULONG, void **, ULONG *);
    typedef HRESULT (WINAPI *GetDisplayNameFn)(void *, const void *, DWORD, void *);
    typedef HRESULT (WINAPI *GetUIObjectOfFn)(void *, HWND, UINT, const void **, REFIID,
                                               UINT *, void **);
    typedef ULONG (WINAPI *ReleaseFn)(void *);
    struct LocalStrRet {
        UINT type;
        union { LPWSTR wide; UINT offset; char narrow[MAX_PATH]; } value;
    };

    static const GUID iid_folder = {0x000214e6, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    static const GUID iid_context_menu = {0x000214e4, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    static const WCHAR recycle_root_name[] = L"::{645FF040-5081-101B-9F08-00AA002F954E}";
    const DWORD empty_flags = SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND;

    HMODULE shell = LoadLibraryW(L"shell32.dll");
    CHECK(shell != NULL);
    if (!shell) return;
    GetDesktopFolderFn get_desktop = (GetDesktopFolderFn)GetProcAddress(shell, "SHGetDesktopFolder");
    ParseDisplayNameFn parse_display = (ParseDisplayNameFn)GetProcAddress(shell, "SHParseDisplayName");
    BindToParentFn bind_parent = (BindToParentFn)GetProcAddress(shell, "SHBindToParent");
    CHECK(get_desktop && parse_display && bind_parent);
    if (!get_desktop || !parse_display || !bind_parent) {
        FreeLibrary(shell);
        return;
    }

    WCHAR root[MAX_PATH], profile[MAX_PATH], first_source[MAX_PATH], second_source[MAX_PATH];
    WCHAR renamed_second[MAX_PATH];
    WCHAR first_from[MAX_PATH + 2] = {0}, second_from[MAX_PATH + 2] = {0};
    WCHAR previous_local[MAX_PATH] = {0};
    DWORD previous_length = GetEnvironmentVariableW(L"LOCALAPPDATA", previous_local,
                                                      ARRAYSIZE(previous_local));
    BOOL had_previous = previous_length && previous_length < ARRAYSIZE(previous_local);
    BOOL profile_active = FALSE;
    void *desktop = NULL, *root_pidl = NULL, *parent = NULL, *recycle_folder = NULL;
    void *enumerator = NULL, *item_pidl[2] = {NULL, NULL};
    void *restore_context = NULL, *empty_context = NULL;
    const void *root_item = NULL;
    HMENU restore_menu = NULL, empty_menu = NULL;

    swprintf(root, ARRAYSIZE(root), L"C:\\Temp\\dlltest-recycle-ns-%lu",
             GetCurrentProcessId());
    swprintf(profile, ARRAYSIZE(profile), L"%ls\\profile", root);
    swprintf(first_source, ARRAYSIZE(first_source), L"%ls\\restore-via-menu.txt", root);
    swprintf(second_source, ARRAYSIZE(second_source), L"%ls\\empty-via-menu.txt", root);
    swprintf(renamed_second, ARRAYSIZE(renamed_second), L"%ls\\empty-via-menu (2).txt", root);
    SHFILEOPSTRUCTW cleanup = {.wFunc = FO_DELETE, .pFrom = root,
                               .fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI};
    SHFileOperationW(&cleanup);
    BOOL fixture = CreateDirectoryW(root, NULL) && CreateDirectoryW(profile, NULL) &&
                   write_shell_test_file(first_source, "namespace restore") &&
                   write_shell_test_file(second_source, "namespace empty");
    CHECK(fixture);
    if (!fixture) goto done;

    if (!SetEnvironmentVariableW(L"LOCALAPPDATA", profile)) {
        CHECK(FALSE);
        goto done;
    }
    profile_active = TRUE;
    lstrcpyW(first_from, first_source);
    lstrcpyW(second_from, second_source);
    SHFILEOPSTRUCTW recycle_first = {.wFunc = FO_DELETE, .pFrom = first_from,
        .fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI};
    SHFILEOPSTRUCTW recycle_second = {.wFunc = FO_DELETE, .pFrom = second_from,
        .fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI};
    CHECK(SHFileOperationW(&recycle_first) == 0 && !recycle_first.fAnyOperationsAborted &&
          GetFileAttributesW(first_source) == INVALID_FILE_ATTRIBUTES);
    CHECK(SHFileOperationW(&recycle_second) == 0 && !recycle_second.fAnyOperationsAborted &&
          GetFileAttributesW(second_source) == INVALID_FILE_ATTRIBUTES);

    DWORD root_attributes = 0;
    CHECK(parse_display(recycle_root_name, NULL, &root_pidl, 0, &root_attributes) == S_OK &&
          root_pidl);
    CHECK(root_pidl != NULL);
    CHECK(get_desktop(&desktop) == S_OK && desktop);
    if (!desktop || !root_pidl) goto done;
    CHECK(bind_parent(root_pidl, &iid_folder, &parent, &root_item) == S_OK && parent && root_item);
    if (!parent || !root_item) goto done;

    struct LocalStrRet root_name = {0};
    CHECK(((GetDisplayNameFn)VT(parent, 11))(parent, root_item, 1, &root_name) == S_OK &&
          root_name.type == 0 && !lstrcmpW(root_name.value.wide, L"Recycle Bin"));
    if (root_name.type == 0 && root_name.value.wide) CoTaskMemFree(root_name.value.wide);

    BindToObjectFn bind_object = (BindToObjectFn)VT(parent, 5);
    CHECK(bind_object(parent, root_item, NULL, &iid_folder, &recycle_folder) == S_OK &&
          recycle_folder);
    if (!recycle_folder) goto done;
    CHECK(((EnumObjectsFn)VT(recycle_folder, 4))(recycle_folder, NULL, 0x40,
                                                  &enumerator) == S_OK && enumerator);
    if (!enumerator) goto done;

    BOOL found_first = FALSE, found_second = FALSE;
    UINT enumerated = 0, recycle_index = 0;
    for (;;) {
        void *item = NULL;
        ULONG fetched = 0;
        HRESULT next = ((NextFn)VT(enumerator, 3))(enumerator, 1, &item, &fetched);
        if (next != S_OK || fetched != 1) {
            if (item) CoTaskMemFree(item);
            CHECK(next == S_FALSE && fetched == 0);
            break;
        }
        ++enumerated;
        WCHAR entry_id[SHELL32_RECYCLE_ID_CAP] = {0};
        WCHAR display[MAX_PATH] = {0}, original[MAX_PATH] = {0};
        ULONGLONG item_bytes = 0;
        DWORD item_attributes = 0;
        BOOL valid_item = Shell32RecycleQuery(NULL, TRUE, recycle_index++, entry_id, display,
                                               original, &item_bytes, &item_attributes) == S_OK;
        CHECK(valid_item);
        if (valid_item) {
            struct LocalStrRet item_name = {0};
            CHECK(((GetDisplayNameFn)VT(recycle_folder, 11))(recycle_folder, item, 1,
                    &item_name) == S_OK && item_name.type == 0 &&
                  !lstrcmpW(item_name.value.wide, display));
            if (item_name.type == 0 && item_name.value.wide)
                CoTaskMemFree(item_name.value.wide);
            if (!lstrcmpW(original, first_source)) {
                CHECK(!found_first);
                found_first = TRUE;
                item_pidl[0] = item;
                item = NULL;
            } else if (!lstrcmpW(original, second_source)) {
                CHECK(!found_second);
                found_second = TRUE;
                item_pidl[1] = item;
                item = NULL;
            }
        }
        if (item) CoTaskMemFree(item);
    }
    CHECK(enumerated == 2 && found_first && found_second);
    if (!item_pidl[0] || !item_pidl[1]) goto done;

    /* Restore a multi-selection where the first original path is free and the
       second one collides. Shell restore must preserve the replacement and
       restore the deleted payload beside it using the deterministic suffix. */
    const void *selection[] = {item_pidl[0], item_pidl[1]};
    GetUIObjectOfFn get_ui_object = (GetUIObjectOfFn)VT(recycle_folder, 10);
    CHECK(get_ui_object(recycle_folder, NULL, ARRAYSIZE(selection), selection,
                        &iid_context_menu, NULL,
                        &restore_context) == S_OK && restore_context);
    if (!restore_context) goto done;
    restore_menu = CreatePopupMenu();
    CHECK(restore_menu != NULL);
    if (!restore_menu) goto done;
    CHECK(((IContextMenu *)restore_context)->lpVtbl->QueryContextMenu(
              (IContextMenu *)restore_context, restore_menu, 0, 0, 0, CMF_NORMAL) == 1 &&
          GetMenuItemCount(restore_menu) == 1);
    WCHAR restore_label[32] = {0};
    CHECK(GetMenuStringW(restore_menu, 0, restore_label, ARRAYSIZE(restore_label),
                         MF_BYPOSITION) > 0 && !lstrcmpW(restore_label, L"Restore"));
    char restore_verb[32] = {0};
    CHECK(((IContextMenu *)restore_context)->lpVtbl->GetCommandString(
              (IContextMenu *)restore_context, 0, GCS_VERBA, NULL, restore_verb,
              ARRAYSIZE(restore_verb)) == S_OK && !strcmp(restore_verb, "restore"));
    CMINVOKECOMMANDINFO restore_invoke = {.cbSize = sizeof(restore_invoke),
        .fMask = CMIC_MASK_FLAG_NO_UI, .hwnd = GetDesktopWindow()};
    CHECK(write_shell_test_file(second_source, "existing replacement"));
    HRESULT multi_restore = ((IContextMenu *)restore_context)->lpVtbl->InvokeCommand(
        (IContextMenu *)restore_context, &restore_invoke);
    CHECK(multi_restore == S_OK);
    CHECK(shell_test_file_matches(first_source, "namespace restore"));
    CHECK(shell_test_file_matches(second_source, "existing replacement"));
    CHECK(shell_test_file_matches(renamed_second, "namespace empty"));
    WCHAR remaining_id[SHELL32_RECYCLE_ID_CAP] = {0};
    WCHAR remaining_name[MAX_PATH] = {0}, remaining_original[MAX_PATH] = {0};
    ULONGLONG remaining_bytes = 0;
    DWORD remaining_attributes = 0;
    CHECK(Shell32RecycleQuery(NULL, TRUE, 0, remaining_id, remaining_name,
                              remaining_original, &remaining_bytes,
                              &remaining_attributes) ==
          HRESULT_FROM_WIN32(ERROR_NO_MORE_FILES));

    const void *root_selection[] = {root_item};
    CHECK(get_ui_object(parent, NULL, 1, root_selection, &iid_context_menu, NULL,
                        &empty_context) == S_OK && empty_context);
    if (!empty_context) goto done;
    empty_menu = CreatePopupMenu();
    CHECK(empty_menu != NULL);
    if (!empty_menu) goto done;
    CHECK(((IContextMenu *)empty_context)->lpVtbl->QueryContextMenu(
              (IContextMenu *)empty_context, empty_menu, 0, 0, 0, CMF_NORMAL) == 1 &&
          GetMenuItemCount(empty_menu) == 1);
    WCHAR empty_label[40] = {0};
    CHECK(GetMenuStringW(empty_menu, 0, empty_label, ARRAYSIZE(empty_label),
                         MF_BYPOSITION) > 0 && !lstrcmpW(empty_label, L"Empty Recycle Bin"));
    char empty_verb[32] = {0};
    CHECK(((IContextMenu *)empty_context)->lpVtbl->GetCommandString(
              (IContextMenu *)empty_context, 0, GCS_VERBA, NULL, empty_verb,
              ARRAYSIZE(empty_verb)) == S_OK && !strcmp(empty_verb, "emptyrecyclebin"));
    CMINVOKECOMMANDINFO empty_invoke = {.cbSize = sizeof(empty_invoke),
        .fMask = CMIC_MASK_FLAG_NO_UI, .hwnd = GetDesktopWindow()};
    CHECK(((IContextMenu *)empty_context)->lpVtbl->InvokeCommand(
              (IContextMenu *)empty_context, &empty_invoke) == S_OK &&
          shell_test_file_matches(second_source, "existing replacement") &&
          shell_test_file_matches(renamed_second, "namespace empty"));
    SHQUERYRBINFO remaining = {.cbSize = sizeof(remaining)};
    CHECK(SHQueryRecycleBinW(L"C:\\", &remaining) == S_OK &&
          remaining.i64NumItems == 0 && remaining.i64Size == 0);
    CHECK(DeleteFileW(second_source));
    CHECK(DeleteFileW(renamed_second));

done:
    if (restore_menu) DestroyMenu(restore_menu);
    if (empty_menu) DestroyMenu(empty_menu);
    if (restore_context) ((ReleaseFn)VT(restore_context, 2))(restore_context);
    if (empty_context) ((ReleaseFn)VT(empty_context, 2))(empty_context);
    if (item_pidl[0]) CoTaskMemFree(item_pidl[0]);
    if (item_pidl[1]) CoTaskMemFree(item_pidl[1]);
    if (enumerator) ((ReleaseFn)VT(enumerator, 2))(enumerator);
    if (recycle_folder) ((ReleaseFn)VT(recycle_folder, 2))(recycle_folder);
    if (parent) ((ReleaseFn)VT(parent, 2))(parent);
    if (desktop) ((ReleaseFn)VT(desktop, 2))(desktop);
    if (root_pidl) CoTaskMemFree(root_pidl);
    if (profile_active) {
        SHEmptyRecycleBinW(NULL, L"C:\\", empty_flags);
        CHECK(SetEnvironmentVariableW(L"LOCALAPPDATA", had_previous ? previous_local : NULL));
    }
    cleanup = (SHFILEOPSTRUCTW){.wFunc = FO_DELETE, .pFrom = root,
        .fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI};
    SHFileOperationW(&cleanup);
    FreeLibrary(shell);
}

static void file_dialog_filter_contract(void)
{
    static const GUID clsid_open = { 0xDC1C5A9C, 0xE88A, 0x4DDE, { 0xA5, 0xA1, 0x60, 0xF8, 0x2A, 0x20, 0xAE, 0xF7 } };
    static const GUID iid_open = { 0xD57C7288, 0xD4AD, 0x4768, { 0xBE, 0x02, 0x9D, 0x96, 0x95, 0x32, 0xD9, 0x60 } };
    typedef struct { LPCWSTR name, spec; } FilterSpec;
    typedef HRESULT (STDMETHODCALLTYPE *SetTypesFn)(void *, UINT, const FilterSpec *);
    HRESULT init = CoInitialize(NULL);
    CHECK(SUCCEEDED(init));
    if (FAILED(init)) return;
    void *dialog = NULL;
    HRESULT hr = CoCreateInstance(&clsid_open, NULL, CLSCTX_INPROC_SERVER, &iid_open, &dialog);
    CHECK(hr == S_OK && dialog != NULL);
    if (dialog) {
        SetTypesFn set_types = (SetTypesFn)(*(void ***)dialog)[4];
        FilterSpec invalid = { NULL, L"*.txt" };
        CHECK(set_types(dialog, 1, &invalid) == E_INVALIDARG);
        FilterSpec valid = { L"Text documents", L"*.txt" };
        CHECK(set_types(dialog, 1, &valid) == S_OK);
        ((ULONG (STDMETHODCALLTYPE *)(void *))(*(void ***)dialog)[2])(dialog);
    }
    CoUninitialize();
}

/* A DLL the program imports refuses to load (its DllMain returns FALSE):
 * as on Windows, the process ends with STATUS_DLL_INIT_FAILED before its
 * entry point runs, here a copy of dlltest started with
 * NOVA_TESTDLL_REFUSE set, which testdll's DllMain answers with FALSE */
static void refused_start(void)
{
    char exe[MAX_PATH], cmd[MAX_PATH + 16];
    GetModuleFileNameA(0, exe, sizeof(exe));
    snprintf(cmd, sizeof(cmd), "\"%s\" child", exe);
    SetEnvironmentVariableA("NOVA_TESTDLL_REFUSE", "1");
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessA(exe, cmd, 0, 0, FALSE, 0, 0, 0, &si, &pi);
    SetEnvironmentVariableA("NOVA_TESTDLL_REFUSE", 0);
    CHECK(ok);
    if (!ok) return;
    CHECK(WaitForSingleObject(pi.hProcess, 20000) == WAIT_OBJECT_0);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    if (code != 0xC0000142) printf("refused DllMain: exit code 0x%08lx\n", (unsigned long)code);
    CHECK(code == 0xC0000142);                   /* STATUS_DLL_INIT_FAILED */
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

/* GetModuleFileName and EnumProcessModules see every module, not just the
 * first 64 (GOG Galaxy's client has 89 at start, and MFC's DllMain fails
 * when GetModuleFileName does not know mfc140u.dll) */
static void many_modules(void)
{
    static const char *const names[] = {
        "activeds", "advapi32", "authz", "bcrypt", "bcryptprimitives", "cabinet", "cfgmgr32",
        "comctl32", "comdlg32", "credui", "crypt32", "dbghelp", "dwmapi", "gdi32", "imagehlp",
        "imm32", "kernelbase", "ktmw32", "mpr", "mscms", "msftedit", "msxml6", "ncrypt",
        "netapi32", "normaliz", "ole32", "oleacc", "oleaut32", "pdh", "powrprof", "propsys",
        "psapi", "riched20", "rpcrt4", "secur32", "sensapi", "setupapi", "shell32", "shfolder",
        "shlwapi", "taskschd", "user32", "userenv", "usp10", "uxtheme", "version", "wevtapi",
        "winspool", "wintab32", "wintrust", "winusb", "wldap32", "wsock32", "wtsapi32",
        "x3daudio1_7", "xinput1_1", "xinput1_2", "xinput1_3", "xinput1_4", "xinput9_1_0",
    };
    char path[MAX_PATH];
    HMODULE last = 0;
    const char *last_name = "";
    for (int i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
        HMODULE m = LoadLibraryA(names[i]);
        if (m) { last = m; last_name = names[i]; }
    }
    typedef BOOL (WINAPI *enumfn)(HANDLE, HMODULE *, DWORD, LPDWORD);
    enumfn en = (enumfn)GetProcAddress(GetModuleHandleA("kernel32.dll"), "K32EnumProcessModules");
    CHECK(en != NULL);
    if (!en) return;
    static HMODULE mods[1024];
    DWORD need = 0;
    CHECK(en(GetCurrentProcess(), mods, sizeof(mods), &need));
    DWORD n = need / sizeof(HMODULE);
    if (n <= 64) printf("many modules: only %lu loaded\n", (unsigned long)n);
    CHECK(n > 64);
    BOOL found = FALSE;
    int unnamed = 0;
    for (DWORD i = 0; i < n && i < 1024; i++) {
        if (mods[i] == last) found = TRUE;
        if (!GetModuleFileNameA(mods[i], path, sizeof(path))) {
            if (!unnamed++) printf("many modules: no file name for module %lu\n", (unsigned long)i);
        }
    }
    CHECK(found);
    CHECK(unnamed == 0);
    DWORD k = last ? GetModuleFileNameA(last, path, sizeof(path)) : 0;
    const char *base = strrchr(path, '\\');
    CHECK(k > 0 && base && !_strnicmp(base + 1, last_name, strlen(last_name)));
}

/* What LibreOffice imports at start: d2d1's D2D1CreateFactory by ordinal 1
 * (and D2D1MakeRotateMatrix by 2), oledlg.dll and fontsub.dll, the
 * clipboard's format list and the C runtime's _s path functions */
static void libreoffice(void)
{
    HMODULE d2 = LoadLibraryA("d2d1.dll");
    CHECK(d2 != NULL);
    CHECK(d2 && GetProcAddress(d2, MAKEINTRESOURCEA(1)) == GetProcAddress(d2, "D2D1CreateFactory"));
    CHECK(d2 && GetProcAddress(d2, MAKEINTRESOURCEA(2)) == GetProcAddress(d2, "D2D1MakeRotateMatrix"));
    HMODULE ole = LoadLibraryA("oledlg.dll"), fs = LoadLibraryA("fontsub.dll");
    typedef UINT (WINAPI *InsertFn)(void *);
    InsertFn ins = ole ? (InsertFn)GetProcAddress(ole, "OleUIInsertObjectW") : NULL;
    CHECK(ins && ins(NULL) == 2);                        /* OLEUI_CANCEL */
    CHECK(fs && GetProcAddress(fs, "CreateFontPackage") != NULL);
    typedef BOOL (WINAPI *FormatsFn)(UINT *, UINT, UINT *);
    FormatsFn formats = (FormatsFn)GetProcAddress(GetModuleHandleA("user32.dll"), "GetUpdatedClipboardFormats");
    UINT list[64], n = 99;
    CHECK(formats && formats(list, 64, &n) && n <= 64);
    HMODULE crt = LoadLibraryA("ucrtbase.dll");
    typedef int (__cdecl *SplitFn)(const wchar_t *, wchar_t *, size_t, wchar_t *, size_t, wchar_t *, size_t,
                                   wchar_t *, size_t);
    typedef int (__cdecl *MakeFn)(wchar_t *, size_t, const wchar_t *, const wchar_t *, const wchar_t *, const wchar_t *);
    SplitFn split = crt ? (SplitFn)GetProcAddress(crt, "_wsplitpath_s") : NULL;
    MakeFn make = crt ? (MakeFn)GetProcAddress(crt, "_wmakepath_s") : NULL;
    wchar_t drv[4], dir[64], name[16], ext[8], path[64], tiny[4];
    CHECK(split && split(L"C:\\Apps\\data\\letter.docx", drv, 4, dir, 64, name, 16, ext, 8) == 0 &&
          !wcscmp(drv, L"C:") && !wcscmp(dir, L"\\Apps\\data\\") && !wcscmp(name, L"letter") && !wcscmp(ext, L".docx"));
    CHECK(split && split(L"C:\\Apps\\letter.docx", NULL, 0, NULL, 0, tiny, 4, NULL, 0) == 34 && !tiny[0]);
    CHECK(make && make(path, 64, L"C:", L"\\Apps", L"sums", L"xlsx") == 0 && !wcscmp(path, L"C:\\Apps\\sums.xlsx"));
    CHECK(make && make(tiny, 4, L"C:", L"\\Apps", L"sums", L"xlsx") == 34);
}

/* The system's delay-load helper (api-ms-win-core-delayload's
 * ResolveDelayLoadedAPI, which Windows' own apps link against through
 * dloadhelper.lib): a descriptor of this image's (its RVAs from this
 * image's base) binds a slot on first use; a DLL that is missing raises
 * ERROR_DELAY_LOAD_FAILED (1285) for the program's handler, as .NET
 * Native's runtime expects when it probes mrt100.dll */
static struct { DWORD attrs, dll, handle, iat, names, bound, unload, stamp; } dl_desc[2];
static HMODULE dl_handle[2];
static ULONG_PTR dl_iat[2][2], dl_names[2][2];
static char dl_dll[] = "kernel32.dll", dl_missing[] = "nosuchdll.dll";
static struct { WORD hint; char name[16]; } dl_proc = { 0, "GetTickCount" };

static void delay_loads(void)
{
    typedef PVOID (WINAPI *ResolveFn)(PVOID, const void *, PVOID, PVOID, ULONG_PTR *, ULONG);
    ResolveFn resolve = (ResolveFn)GetProcAddress(GetModuleHandleA("kernel32.dll"), "ResolveDelayLoadedAPI");
    CHECK(resolve != NULL);
    if (!resolve) return;
    BYTE *base = (BYTE *)GetModuleHandleA(NULL);
    const char *names[2] = { dl_dll, dl_missing };
    for (int i = 0; i < 2; i++) {
        dl_desc[i].attrs = 1;                                   /* RVA-based */
        dl_desc[i].dll = (DWORD)((BYTE *)names[i] - base);
        dl_desc[i].handle = (DWORD)((BYTE *)&dl_handle[i] - base);
        dl_desc[i].iat = (DWORD)((BYTE *)dl_iat[i] - base);
        dl_desc[i].names = (DWORD)((BYTE *)dl_names[i] - base);
        dl_names[i][0] = (ULONG_PTR)((BYTE *)&dl_proc - base);
    }
    PVOID f = resolve(base, &dl_desc[0], NULL, NULL, &dl_iat[0][0], 0);
    CHECK(f != NULL && f == (PVOID)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetTickCount"));
    CHECK(dl_iat[0][0] == (ULONG_PTR)f && dl_handle[0] == GetModuleHandleA("kernel32.dll"));
    DWORD code = 0;
    /* (the code is read in the handler, not the filter: clang 18 with
     * -fasync-exceptions now and then loops forever building the SEH state
     * table of a filter that assigns, which hung builds for hours) */
    __try {
        resolve(base, &dl_desc[1], NULL, NULL, &dl_iat[1][0], 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        code = GetExceptionCode();
    }
    CHECK(code == 1285 && dl_iat[1][0] == 0);                  /* ERROR_DELAY_LOAD_FAILED */
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "child")) {
        printf("FAIL: the child started although testdll refused to load\n");   /* (never runs) */
        return 3;
    }

    /* Static import works and DllMain(PROCESS_ATTACH) ran once at load */
    CHECK(testdll_add(20, 22) == 42);
    CHECK(testdll_process_attach() == 1);

    /* This (first) thread saw its TLS initializer */
    CHECK(testdll_get_tls() == 0xABCD);
    testdll_set_tls(0x9999);

    /* New threads: DLL_THREAD_ATTACH fires and each gets its own TLS */
    long attach_before = testdll_thread_attach();
    HANDLE t[3];
    for (int i = 0; i < 3; i++) t[i] = CreateThread(0, 0, tworker, 0, 0, 0);
    WaitForMultipleObjects(3, t, TRUE, 5000);
    for (int i = 0; i < 3; i++) CloseHandle(t[i]);
    CHECK(testdll_thread_attach() == attach_before + 3);
    CHECK(tls_ok == 3);
    CHECK(testdll_get_tls() == 0x9999);          /* our TLS untouched by the workers */

    /* GetProcAddress on the already-loaded module */
    HMODULE h = GetModuleHandleA("testdll.dll");
    CHECK(h != NULL);
    typedef int (*addfn)(int, int);
    addfn f = (addfn)GetProcAddress(h, "testdll_add");
    CHECK(f != NULL && f(100, 1) == 101);

    /* LoadLibrary of a not-yet-loaded DLL, then GetProcAddress */
    HMODULE k = LoadLibraryA("kernel32.dll");
    CHECK(k != NULL);
    void *p = (void *)GetProcAddress(k, "Sleep");
    CHECK(p != NULL);
    FreeLibrary(k);

    many_modules();
    ordinals();
    imagelist_stream();
    shell_file_type_name();
    shell_drag_query_file_contract();
    shell_file_info_a_short_size();
    common_dialog_public_abi();
    shell_folders();
    shell_context_menu_actions();
    shell_file_operations();
    shell_recent_docs_path_formats();
    toolbar_button_width();
    toolbar_wrap_layout();
    statusbar_parts_and_text();
    tab_capacity();
    treeview_extended_style();
    treeview_ctrl_navigation_scroll();
    treeview_fullrow_selection_outline();
    listview_ownerdata_count();
    listview_tile_contract();
    imagelist_resize_contract();
    header_unicode_format();
    header_ansi_notifications();
    listview_header_column_click();
    comboex_unicode_format();
    comboex_ansi_notifications();
    shell_item_enum_pointers();
    taskbar_initialization_contract();
    get_char_width_contract();
    extended_key_mapping();
    monitor_info_contract();
    dsa_set_index_contract();
    property_store();
    shell_file_property_store();
    clipboard_contract();
    ole_format_enumerator();
    shell_image_list_selector();
    shell_stock_icon_contract();
    shell_recycle_bin_contract();
    shell_recycle_namespace_contract();
    file_dialog_filter_contract();
    refused_start();
    libreoffice();
    delay_loads();

    printf("DLL/TLS self-test: %d passed, %d failed\n", pass, fail);
    return fail;
}
