/* Ring 3 Notepad. The document is an ordinary Win32 EDIT control; all
 * editing, selection, clipboard, keyboard navigation and painting belong
 * to USER32 rather than the kernel compositor. */
#include <windows.h>
#include <commdlg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { ID_EDIT = 100, ID_NEW, ID_OPEN, ID_SAVE, ID_EXIT };
static HWND editor;
static char path[MAX_PATH];
static bool dirty;

static bool choose_path(HWND owner, bool save_as)
{
    WCHAR name[MAX_PATH] = {0};
    if (*path) MultiByteToWideChar(CP_UTF8, 0, path, -1, name, MAX_PATH);
    OPENFILENAMEW dialog = {0};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"Text Documents (*.txt)\0*.txt\0All Files (*.*)\0*.*\0\0";
    dialog.lpstrFile = name;
    dialog.nMaxFile = MAX_PATH;
    dialog.lpstrDefExt = L"txt";
    dialog.Flags = OFN_PATHMUSTEXIST | (save_as ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (!(save_as ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))) return false;
    return WideCharToMultiByte(CP_UTF8, 0, name, -1, path, sizeof(path), NULL, NULL) > 0;
}

static void title(HWND window)
{
    char name[MAX_PATH + 16];
    const char *base = path;
    for (const char *p = path; *p; ++p) if (*p == '\\' || *p == '/') base = p + 1;
    snprintf(name, sizeof(name), "%s%s - Notepad", dirty ? "*" : "", *base ? base : "Untitled");
    SetWindowTextA(window, name);
}

static bool load(HWND window, const char *filename)
{
    HANDLE file = CreateFileA(filename, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    DWORD got = 0;
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart <= 1024 * 1024;
    char *data = ok ? HeapAlloc(GetProcessHeap(), 0, (SIZE_T)size.QuadPart + 1) : NULL;
    if (ok && !data) ok = false;
    if (ok) ok = ReadFile(file, data, (DWORD)size.QuadPart, &got, NULL) && got == size.QuadPart;
    CloseHandle(file);
    if (ok) {
        data[got] = 0;
        SetWindowTextA(editor, data);
        strncpy(path, filename, sizeof(path) - 1);
        path[sizeof(path) - 1] = 0;
        dirty = false;
        title(window);
    }
    if (data) HeapFree(GetProcessHeap(), 0, data);
    return ok;
}

static bool save(HWND window)
{
    if (!path[0] && !choose_path(window, true)) return false;
    DWORD length = (DWORD)GetWindowTextLengthA(editor);
    char *data = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)length + 1);
    if (!data) return false;
    GetWindowTextA(editor, data, (int)length + 1);
    HANDLE file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD written = 0;
    bool ok = file != INVALID_HANDLE_VALUE && WriteFile(file, data, length, &written, NULL) && written == length;
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    HeapFree(GetProcessHeap(), 0, data);
    if (ok) { dirty = false; title(window); }
    else MessageBoxA(window, "Could not save this document.", "Notepad", MB_OK | MB_ICONERROR);
    return ok;
}

static HMENU make_menu(void)
{
    HMENU bar = CreateMenu(), file = CreatePopupMenu(), edit = CreatePopupMenu();
    AppendMenuA(file, MF_STRING, ID_NEW, "New\tCtrl+N");
    AppendMenuA(file, MF_STRING, ID_OPEN, "Open...\tCtrl+O");
    AppendMenuA(file, MF_STRING, ID_SAVE, "Save\tCtrl+S");
    AppendMenuA(file, MF_SEPARATOR, 0, NULL);
    AppendMenuA(file, MF_STRING, ID_EXIT, "Exit");
    AppendMenuA(edit, MF_STRING, EM_UNDO, "Undo\tCtrl+Z");
    AppendMenuA(edit, MF_SEPARATOR, 0, NULL);
    AppendMenuA(edit, MF_STRING, WM_CUT, "Cut\tCtrl+X");
    AppendMenuA(edit, MF_STRING, WM_COPY, "Copy\tCtrl+C");
    AppendMenuA(edit, MF_STRING, WM_PASTE, "Paste\tCtrl+V");
    AppendMenuA(edit, MF_STRING, EM_SETSEL, "Select All\tCtrl+A");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)file, "File");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)edit, "Edit");
    return bar;
}

static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_CREATE:
        editor = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_LEFT | ES_MULTILINE |
            ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_NOHIDESEL,
            0, 0, 0, 0, window, (HMENU)(INT_PTR)ID_EDIT, GetModuleHandleA(NULL), NULL);
        if (!editor) return -1;
        SendMessageA(editor, EM_SETLIMITTEXT, 1024 * 1024, 0);
        return 0;
    case WM_SIZE:
        if (editor) MoveWindow(editor, 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
        return 0;
    case WM_COMMAND:
        if ((HWND)lp == editor && HIWORD(wp) == EN_CHANGE) { dirty = true; title(window); return 0; }
        switch (LOWORD(wp)) {
        case ID_NEW: {
            if (dirty) {
                int answer = MessageBoxA(window, "Save changes before creating a new document?", "Notepad", MB_YESNOCANCEL | MB_ICONQUESTION);
                if (answer == IDCANCEL || (answer == IDYES && !save(window))) break;
            }
            SetWindowTextA(editor, ""); path[0] = 0; dirty = false; title(window); break;
        }
        case ID_OPEN:
            if (choose_path(window, false) && !load(window, path))
                MessageBoxA(window, "Could not open this document.", "Notepad", MB_OK | MB_ICONERROR);
            break;
        case ID_SAVE: save(window); break;
        case ID_EXIT: DestroyWindow(window); break;
        case EM_UNDO: case WM_CUT: case WM_COPY: case WM_PASTE:
            SendMessageA(editor, (UINT)LOWORD(wp), 0, 0); break;
        case EM_SETSEL:
            SendMessageA(editor, EM_SETSEL, 0, -1); SetFocus(editor); break;
        }
        return 0;
    case WM_KEYDOWN:
        if (GetKeyState(VK_CONTROL) < 0) {
            if (wp == 'S') { save(window); return 0; }
            if (wp == 'N') { SendMessageA(window, WM_COMMAND, ID_NEW, 0); return 0; }
            if (wp == 'O') { SendMessageA(window, WM_COMMAND, ID_OPEN, 0); return 0; }
        }
        break;
    case WM_CLOSE:
        if (dirty) {
            int answer = MessageBoxA(window, "Save changes before closing?", "Notepad", MB_YESNOCANCEL | MB_ICONQUESTION);
            if (answer == IDCANCEL || (answer == IDYES && !save(window))) return 0;
        }
        DestroyWindow(window); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(window, message, wp, lp);
}

int main(int argc, char **argv)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleA(NULL);
    WNDCLASSA wc = { .lpfnWndProc = proc, .hInstance = instance,
        .hCursor = LoadCursorA(NULL, IDC_IBEAM), .lpszClassName = "LuceNotepad" };
    if (!RegisterClassA(&wc)) return 1;
    HWND window = CreateWindowExA(0, wc.lpszClassName, "Untitled - Notepad", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 760, 520, NULL, make_menu(), instance, NULL);
    if (!window) return 1;
    if (argc > 1 && !load(window, argv[1]))
        MessageBoxA(window, "The requested file could not be opened.", "Notepad", MB_OK | MB_ICONERROR);
    ShowWindow(window, SW_SHOW); SetFocus(editor);
    MSG msg;
    BOOL result;
    while ((result = GetMessageA(&msg, NULL, 0, 0)) > 0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    return result < 0 ? 1 : (int)msg.wParam;
}
