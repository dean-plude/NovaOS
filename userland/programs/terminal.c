/* The terminal hosts cmd.exe through Win32 ConPTY and draws its VT grid. */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include "vterm.h"
#include "native_window_paint.h"
#include "../../kernel/apps/terminal_style.h"

static HPCON console;
static HANDLE console_input, console_output, child;
static VTerm *term;
static VTermScreen *screen;
static COORD dimensions;
static int cell_width;
static bool cursor_visible = true;
static WCHAR lead_surrogate;

static void release_handle(HANDLE *handle)
{
    if (*handle) CloseHandle(*handle);
    *handle = NULL;
}

static void close_session(void)
{
    release_handle(&console_input);
    if (console) {
        ClosePseudoConsole(console);
        console = NULL;
    }
    release_handle(&console_output);
    release_handle(&child);
    if (term) {
        vterm_free(term);
        term = NULL;
        screen = NULL;
    }
}

static bool create_process(void)
{
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &bytes);
    LPPROC_THREAD_ATTRIBUTE_LIST attr = HeapAlloc(GetProcessHeap(), 0, bytes);
    if (!attr) return false;
    bool started = false;
    if (InitializeProcThreadAttributeList(attr, 1, 0, &bytes)) {
        if (UpdateProcThreadAttribute(attr, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                      console, sizeof(console), NULL, NULL)) {
            WCHAR path[MAX_PATH], line[MAX_PATH + 4];
            UINT length = GetSystemDirectoryW(path, MAX_PATH);
            if (length && length < MAX_PATH - 8) {
                wcscat(path, L"\\cmd.exe");
                swprintf(line, sizeof(line)/sizeof(*line), L"\"%ls\"", path);
                STARTUPINFOEXW startup = {0};
                startup.StartupInfo.cb = sizeof(startup);
                startup.lpAttributeList = attr;
                PROCESS_INFORMATION process = {0};
                if (CreateProcessW(path, line, NULL, NULL, FALSE, EXTENDED_STARTUPINFO_PRESENT,
                                   NULL, NULL, &startup.StartupInfo, &process)) {
                    child = process.hProcess;
                    CloseHandle(process.hThread);
                    started = true;
                }
            }
        }
        DeleteProcThreadAttributeList(attr);
    }
    HeapFree(GetProcessHeap(), 0, attr);
    return started;
}

static void write_input(const char *bytes, size_t count, void *unused)
{
    (void)unused;
    DWORD written;
    if (console_input && count) WriteFile(console_input, bytes, (DWORD)count, &written, NULL);
}

static int property(VTermProp prop, VTermValue *value, void *unused)
{
    (void)unused;
    if (prop == VTERM_PROP_CURSORVISIBLE) cursor_visible = value->boolean != 0;
    return 1;
}

static bool open_session(COORD size)
{
    HANDLE read_input = NULL, write_output = NULL;
    SECURITY_ATTRIBUTES attr = {sizeof(attr), NULL, FALSE};
    bool opened = false;
    if (CreatePipe(&read_input, &console_input, &attr, 0) &&
        CreatePipe(&console_output, &write_output, &attr, 0) &&
        CreatePseudoConsole(size, read_input, write_output, 0, &console) == S_OK) {
        dimensions = size;
        term = vterm_new(size.Y, size.X);
        if (term) {
            static const VTermScreenCallbacks callbacks = {.settermprop = property};
            vterm_set_utf8(term, 1);
            vterm_output_set_callback(term, write_input, NULL);
            screen = vterm_obtain_screen(term);
            if (screen) {
                vterm_screen_set_callbacks(screen, &callbacks, NULL);
                vterm_screen_enable_altscreen(screen, 1);
                vterm_screen_reset(screen, 1);
                opened = create_process();
            }
        }
    }
    release_handle(&read_input);
    release_handle(&write_output);
    if (!opened) close_session();
    return opened;
}

/* A single UI thread owns both the VT parser and paint state. Reading only
 * bytes already queued on the anonymous pipe keeps message dispatch live. */
static void receive_output(HWND w)
{
    if (!console_output || !term) return;
    bool changed = false;
    char data[4096];
    for (int block = 0; block < 16; ++block) {
        DWORD available, bytes;
        if (!PeekNamedPipe(console_output, NULL, 0, NULL, &available, NULL) || !available) break;
        DWORD request = available < sizeof(data) ? available : sizeof(data);
        if (!ReadFile(console_output, data, request, &bytes, NULL) || !bytes) break;
        vterm_input_write(term, data, bytes);
        changed = true;
    }
    if (changed) {
        vterm_screen_flush_damage(screen);
        InvalidateRect(w, NULL, FALSE);
    }
    if (WaitForSingleObject(child, 0) == WAIT_OBJECT_0) {
        DWORD remaining;
        if (!PeekNamedPipe(console_output, NULL, 0, NULL, &remaining, NULL) || !remaining) DestroyWindow(w);
    }
}

static void resize_terminal(HWND w)
{
    RECT r;
    GetClientRect(w, &r);
    int cols = cell_width ? (r.right - px(T_PAD * 2)) / cell_width : 1;
    int rows = (logical(r.bottom) - T_PAD * 2) / T_LINE_H;
    if (cols > T_COLS) cols = T_COLS;
    if (rows > T_ROWS) rows = T_ROWS;
    COORD size = {(SHORT)(cols > 0 ? cols : 1), (SHORT)(rows > 0 ? rows : 1)};
    if (!console || !term || (size.X == dimensions.X && size.Y == dimensions.Y)) return;
    if (ResizePseudoConsole(console, size) == S_OK) {
        vterm_set_size(term, size.Y, size.X);
        dimensions = size;
        InvalidateRect(w, NULL, FALSE);
    }
}

static void update_font(HWND w)
{
    UINT current = GetDpiForWindow(w);
    dpi = current ? current : 96;
    if (font) DeleteObject(font);
    font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       0, 0, ANTIALIASED_QUALITY, FIXED_PITCH, L"Cascadia Mono");
    cell_width = px(8);
    HDC measure = GetDC(w);
    if (measure) {
        HGDIOBJ old = SelectObject(measure, font);
        SIZE size;
        if (GetTextExtentPoint32W(measure, L"M", 1, &size) && size.cx > 0) cell_width = size.cx;
        SelectObject(measure, old);
        ReleaseDC(w, measure);
    }
}

static COLORREF cell_color(VTermColor color, bool foreground)
{
    if (foreground && VTERM_COLOR_IS_DEFAULT_FG(&color)) return T_FG;
    if (!foreground && VTERM_COLOR_IS_DEFAULT_BG(&color)) return T_BG;
    vterm_screen_convert_color_to_rgb(screen, &color);
    return RGB(color.rgb.red, color.rgb.green, color.rgb.blue);
}

static int append_char(WCHAR *text, uint32_t c)
{
    if (c <= 0xffff) { text[0] = (WCHAR)c; return 1; }
    if (c > 0x10ffff) { text[0] = 0xfffd; return 1; }
    c -= 0x10000;
    text[0] = (WCHAR)(0xd800 | (c >> 10));
    text[1] = (WCHAR)(0xdc00 | (c & 0x3ff));
    return 2;
}

static void draw_screen(HWND w)
{
    PAINTSTRUCT ps;
    dc = BeginPaint(w, &ps);
    update = ps.rcPaint;
    GdiFillRect(client(w), T_BG);
    if (!screen) {
        EndPaint(w, &ps);
        return;
    }
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    int x0 = px(T_PAD);
    for (int row = 0; row < dimensions.Y; ++row) {
        int y = px(T_PAD + row * T_LINE_H);
        for (int col = 0; col < dimensions.X; ++col) {
            VTermScreenCell cell;
            if (!vterm_screen_get_cell(screen, (VTermPos){row,col}, &cell) || !cell.width) continue;
            COLORREF fg = cell_color(cell.fg, true), bg = cell_color(cell.bg, false);
            if (cell.attrs.reverse) { COLORREF swap = fg; fg = bg; bg = swap; }
            int x = x0 + col * cell_width;
            if (bg != T_BG) {
                RECT rect = {x,y,x + cell.width * cell_width,y + px(T_LINE_H)};
                HBRUSH brush = CreateSolidBrush(bg);
                if (brush) { FillRect(dc, &rect, brush); DeleteObject(brush); }
            }
            WCHAR text[VTERM_MAX_CHARS_PER_CELL * 2];
            int count = 0;
            for (unsigned i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell.chars[i]; ++i)
                count += append_char(text + count, cell.chars[i]);
            if (count) {
                SetTextColor(dc, fg);
                TextOutW(dc, x, y, text, count);
            }
        }
    }
    if (cursor_visible && GetActiveWindow() == w) {
        VTermPos cursor;
        vterm_state_get_cursorpos(vterm_obtain_state(term), &cursor);
        int x = x0 + cursor.col * cell_width, y = px(T_PAD + cursor.row * T_LINE_H + 15);
        RECT rect = {x,y,x+cell_width,y+px(2)};
        HBRUSH brush = CreateSolidBrush(T_FG);
        if (brush) { FillRect(dc, &rect, brush); DeleteObject(brush); }
    }
    SelectObject(dc, old);
    EndPaint(w, &ps);
}

static bool send_key(WPARAM key)
{
    static const unsigned char named[] = {
        [VK_UP] = VTERM_KEY_UP, [VK_DOWN] = VTERM_KEY_DOWN, [VK_LEFT] = VTERM_KEY_LEFT, [VK_RIGHT] = VTERM_KEY_RIGHT,
        [VK_HOME] = VTERM_KEY_HOME, [VK_END] = VTERM_KEY_END, [VK_PRIOR] = VTERM_KEY_PAGEUP, [VK_NEXT] = VTERM_KEY_PAGEDOWN,
        [VK_INSERT] = VTERM_KEY_INS, [VK_DELETE] = VTERM_KEY_DEL,
    };
    VTermKey code = key < sizeof(named) ? (VTermKey)named[key] : VTERM_KEY_NONE;
    if (key >= VK_F1 && key <= VK_F12) code = VTERM_KEY_FUNCTION((int)(key - VK_F1 + 1));
    if (!term || !code) return false;
    int modifiers = VTERM_MOD_NONE;
    if (GetKeyState(VK_SHIFT) < 0) modifiers |= VTERM_MOD_SHIFT;
    if (GetKeyState(VK_CONTROL) < 0) modifiers |= VTERM_MOD_CTRL;
    if (GetKeyState(VK_MENU) < 0) modifiers |= VTERM_MOD_ALT;
    vterm_keyboard_key(term, code, (VTermModifier)modifiers);
    return true;
}

static void send_character(WPARAM character)
{
    uint32_t c = (uint32_t)character;
    if (!term) return;
    if (c >= 0xd800 && c <= 0xdbff) { lead_surrogate = (WCHAR)c; return; }
    if (c >= 0xdc00 && c <= 0xdfff && lead_surrogate)
        c = 0x10000 + ((lead_surrogate - 0xd800) << 10) + (c - 0xdc00);
    lead_surrogate = 0;
    if (c == '\b') vterm_keyboard_key(term, VTERM_KEY_BACKSPACE, VTERM_MOD_NONE);
    else if (c == '\r') vterm_keyboard_key(term, VTERM_KEY_ENTER, VTERM_MOD_NONE);
    else if (c == '\t') vterm_keyboard_key(term, VTERM_KEY_TAB, VTERM_MOD_NONE);
    else if (c == 27) vterm_keyboard_key(term, VTERM_KEY_ESCAPE, VTERM_MOD_NONE);
    else if (c > 0 && c < 32) vterm_keyboard_unichar(term, 'a' + c - 1, VTERM_MOD_CTRL);
    else vterm_keyboard_unichar(term, c, VTERM_MOD_NONE);
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: draw_screen(w); return 0;
    case WM_TIMER: receive_output(w); return 0;
    case WM_KEYDOWN:
        if (send_key(wp)) return 0;
        break;
    case WM_CHAR: send_character(wp); return 0;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        update_font(w);
        SetWindowPos(w, NULL, r->left, r->top, r->right-r->left, r->bottom-r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE: resize_terminal(w); break;
    case WM_ACTIVATE: InvalidateRect(w, NULL, FALSE); break;
    case WM_DESTROY:
        KillTimer(w, 1);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

int main(void)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {
        .lpfnWndProc = window_proc, .hInstance = instance,
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)), .lpszClassName = L"NovaTerminal",
    };
    if (!RegisterClassW(&cls)) return 1;
    UINT system_dpi = GetDpiForSystem();
    if (system_dpi) dpi = system_dpi;
    RECT frame = {0, 0, px(760), px(440)};
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    HWND w = CreateWindowExW(0, cls.lpszClassName, L"Terminal", WS_OVERLAPPEDWINDOW,
                            CW_USEDEFAULT, CW_USEDEFAULT, frame.right-frame.left, frame.bottom-frame.top,
                            NULL, NULL, instance, NULL);
    if (!w) return 1;
    update_font(w);
    if (!open_session((COORD){80,25}) || !SetTimer(w, 1, 20, NULL)) {
        DestroyWindow(w);
        close_session();
        if (font) DeleteObject(font);
        return 1;
    }
    resize_terminal(w);
    ShowWindow(w, SW_SHOW);
    UpdateWindow(w);
    MSG msg;
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    close_session();
    if (font) DeleteObject(font);
    return result < 0;
}
