/* The terminal hosts console processes through Win32 ConPTY and draws their VT grid. */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include "vterm.h"
#include "native_window_paint.h"
#include "../../kernel/apps/terminal_style.h"
#include "terminal_novarun.h"

__declspec(dllimport) LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR command, int *count);
__declspec(dllimport) HRESULT WINAPI NovaAdoptPseudoConsole(HANDLE console, HANDLE in, HANDLE out, HPCON *pc);

static HPCON console;
static HANDLE console_input, console_output, child;
static bool hosted_session;
static VTerm *term;
static VTermScreen *screen;
static COORD dimensions;
static int cell_width;
static HFONT ui_font;
static bool cursor_visible = true, alternate_screen;
static int suppressed_character;
static int history_start, history_count, scroll_back;

typedef struct {
    int columns;
    VTermScreenCell cells[T_COLS];
} HistoryLine;
static HistoryLine *history;

typedef struct { int row, col; } TextPoint;
static TextPoint anchor, selection_end;
static bool selecting;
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
    if (history) {
        HeapFree(GetProcessHeap(), 0, history);
        history = NULL;
    }
}

static bool create_process(LPWSTR command)
{
    WCHAR path[MAX_PATH], line[MAX_PATH + 4];
    LPCWSTR image = NULL;
    if (!command) {
        UINT length = GetSystemDirectoryW(path, MAX_PATH);
        if (!length || length >= MAX_PATH - 8) return false;
        wcscat(path, L"\\cmd.exe");
        swprintf(line, sizeof(line) / sizeof(*line), L"\"%ls\"", path);
        image = path;
        command = line;
    }

    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &bytes);
    LPPROC_THREAD_ATTRIBUTE_LIST attr = HeapAlloc(GetProcessHeap(), 0, bytes);
    if (!attr) return false;
    bool started = false;
    if (InitializeProcThreadAttributeList(attr, 1, 0, &bytes)) {
        if (UpdateProcThreadAttribute(attr, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                      console, sizeof(console), NULL, NULL)) {
            STARTUPINFOEXW startup = {0};
            startup.StartupInfo.cb = sizeof(startup);
            startup.lpAttributeList = attr;
            PROCESS_INFORMATION process = {0};
            if (CreateProcessW(image, command, NULL, NULL, FALSE, EXTENDED_STARTUPINFO_PRESENT,
                               NULL, NULL, &startup.StartupInfo, &process)) {
                child = process.hProcess;
                CloseHandle(process.hThread);
                started = true;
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
    if (prop == VTERM_PROP_ALTSCREEN) {
        alternate_screen = value->boolean != 0;
        scroll_back = 0;
        anchor = selection_end;
    }
    return 1;
}

static int clamp(int value, int minimum, int maximum)
{
    return value < minimum ? minimum : value > maximum ? maximum : value;
}

static void reset_selection(void)
{
    anchor = selection_end;
    selecting = false;
}

static VTermScreenCell blank_cell(void)
{
    VTermScreenCell cell = {.width = 1};
    vterm_color_rgb(&cell.fg, GetRValue(T_FG), GetGValue(T_FG), GetBValue(T_FG));
    vterm_color_rgb(&cell.bg, GetRValue(T_BG), GetGValue(T_BG), GetBValue(T_BG));
    cell.fg.type |= VTERM_COLOR_DEFAULT_FG;
    cell.bg.type |= VTERM_COLOR_DEFAULT_BG;
    return cell;
}

static int push_line(int columns, const VTermScreenCell *cells, void *unused)
{
    (void)unused;
    if (history_count == T_ROWS) {
        history_start = (history_start + 1) % T_ROWS;
        --history_count;
    }
    HistoryLine *line = &history[(history_start + history_count) % T_ROWS];
    line->columns = clamp(columns, 0, T_COLS);
    memcpy(line->cells, cells, (size_t)line->columns * sizeof(*cells));
    ++history_count;
    if (scroll_back) scroll_back = clamp(scroll_back + 1, 0, history_count);
    reset_selection();
    return 1;
}

static int pop_line(int columns, VTermScreenCell *cells, void *unused)
{
    (void)unused;
    if (!history_count) return 0;
    const HistoryLine *line = &history[(history_start + --history_count) % T_ROWS];
    VTermScreenCell blank = blank_cell();
    for (int c = 0; c < columns;) {
        VTermScreenCell cell = c < line->columns ? line->cells[c] : blank;
        if (cell.width < 1 || cell.width > columns - c) cell = blank;
        cells[c] = cell;
        if (cell.width == 2) cells[c + 1] = (VTermScreenCell){0};
        c += cell.width;
    }
    if (scroll_back > history_count) scroll_back = history_count;
    reset_selection();
    return 1;
}

static int clear_history(void *unused)
{
    (void)unused;
    history_start = history_count = scroll_back = 0;
    reset_selection();
    return 1;
}

static int first_row(void)
{
    return alternate_screen ? 0 : history_count - scroll_back;
}

static int total_rows(void)
{
    return (alternate_screen ? 0 : history_count) + dimensions.Y;
}

static VTermScreenCell cell_at(int row, int col)
{
    if (row < 0 || row >= total_rows() || col < 0 || col >= dimensions.X) return blank_cell();
    if (!alternate_screen) {
        if (row < history_count) {
            const HistoryLine *line = &history[(history_start + row) % T_ROWS];
            return col < line->columns ? line->cells[col] : blank_cell();
        }
        row -= history_count;
    }
    VTermScreenCell cell;
    return vterm_screen_get_cell(screen, (VTermPos){row, col}, &cell) ? cell : blank_cell();
}

static bool point_before(TextPoint first, TextPoint second)
{
    return first.row < second.row || (first.row == second.row && first.col < second.col);
}

static bool selection_bounds(TextPoint *first, TextPoint *end)
{
    if (point_before(anchor, selection_end)) {
        *first = anchor;
        *end = selection_end;
        return true;
    }
    *first = selection_end;
    *end = anchor;
    return point_before(*first, *end);
}

static void scroll_view(HWND w, int rows)
{
    if (!alternate_screen) scroll_back = clamp(scroll_back + rows, 0, history_count);
    InvalidateRect(w, NULL, FALSE);
}

static bool open_session(COORD size, LPWSTR command, HANDLE hosted)
{
    history = HeapAlloc(GetProcessHeap(), 0, T_ROWS * sizeof(*history));
    if (!history) return false;
    HANDLE read_input = NULL, write_output = NULL;
    SECURITY_ATTRIBUTES attr = {sizeof(attr), NULL, FALSE};
    bool opened = false;
    if (CreatePipe(&read_input, &console_input, &attr, 0) &&
        CreatePipe(&console_output, &write_output, &attr, 0) &&
        (hosted ? NovaAdoptPseudoConsole(hosted, read_input, write_output, &console) :
                  CreatePseudoConsole(size, read_input, write_output, 0, &console)) == S_OK) {
        dimensions = size;
        term = vterm_new(size.Y, size.X);
        if (term) {
            static const VTermScreenCallbacks callbacks = {
                .settermprop = property, .sb_pushline = push_line,
                .sb_popline = pop_line, .sb_clear = clear_history,
            };
            vterm_set_utf8(term, 1);
            vterm_output_set_callback(term, write_input, NULL);
            screen = vterm_obtain_screen(term);
            if (screen) {
                vterm_screen_set_callbacks(screen, &callbacks, NULL);
                vterm_screen_enable_altscreen(screen, 1);
                vterm_screen_reset(screen, 1);
                opened = hosted || create_process(command);
            }
        }
    }
    release_handle(&read_input);
    release_handle(&write_output);
    if (!opened) close_session();
    return opened;
}

static bool open_requested_session(COORD size)
{
    int count;
    LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return false;
    /* The caller passes one encoded Win32 command-line argument. Removing
     * that encoding here leaves the child's original quoting intact. */
    bool opened = false;
    if (count == 1) opened = open_session(size, NULL, NULL);
    else if (count == 3 && !lstrcmpW(args[1], L"--command") && args[2][0])
        opened = open_session(size, args[2], NULL);
    else if (count == 3 && !lstrcmpW(args[1], L"--host-console") && args[2][0] >= '0' && args[2][0] <= '9') {
        WCHAR *end;
        ULONG value = wcstoul(args[2], &end, 10);
        if (value && !*end && !(value & 3)) {
            HANDLE handle = (HANDLE)(ULONG_PTR)value;
            opened = open_session(size, NULL, handle);
            if (opened) CloseHandle(handle);     /* the pipe pumps own their duplicates */
            hosted_session = opened;
        }
    }
    LocalFree(args);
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
        if (!PeekNamedPipe(console_output, NULL, 0, NULL, &available, NULL)) {
            if (hosted_session) { DestroyWindow(w); return; }
            break;
        }
        if (!available) break;
        DWORD request = available < sizeof(data) ? available : sizeof(data);
        if (!ReadFile(console_output, data, request, &bytes, NULL) || !bytes) break;
        capture_conpty(data, bytes);
        vterm_input_write(term, data, bytes);
        changed = true;
    }
    if (changed) {
        vterm_screen_flush_damage(screen);
        InvalidateRect(w, NULL, FALSE);
    }
    if (child && WaitForSingleObject(child, 0) == WAIT_OBJECT_0) {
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
        reset_selection();
        InvalidateRect(w, NULL, FALSE);
    }
}

static void update_font(HWND w)
{
    UINT current = GetDpiForWindow(w);
    dpi = current ? current : 96;
    if (font) DeleteObject(font);
    if (ui_font) DeleteObject(ui_font);
    font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       0, 0, ANTIALIASED_QUALITY, FIXED_PITCH, L"Cascadia Mono");
    ui_font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         0, 0, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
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
    TextPoint first, end;
    bool selection = selection_bounds(&first, &end);
    int viewport = first_row();
    for (int row = 0; row < dimensions.Y; ++row) {
        int y = px(T_PAD + row * T_LINE_H);
        for (int col = 0; col < dimensions.X; ++col) {
            int line = viewport + row;
            VTermScreenCell cell = cell_at(line, col);
            if (!cell.width || cell.chars[0] == UINT32_MAX) continue;
            COLORREF fg = cell_color(cell.fg, true), bg = cell_color(cell.bg, false);
            if (cell.attrs.reverse) { COLORREF swap = fg; fg = bg; bg = swap; }
            TextPoint here = {line, col}, next = {line, col + cell.width};
            if (selection && point_before(first, next) && point_before(here, end)) {
                bg = RGB((GetRValue(bg) * 165 + 76 * 90) / 255,
                         (GetGValue(bg) * 165 + 194 * 90) / 255,
                         (GetBValue(bg) * 165 + 255 * 90) / 255);
            }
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
    if (!scroll_back && cursor_visible && GetActiveWindow() == w) {
        VTermPos cursor;
        vterm_state_get_cursorpos(vterm_obtain_state(term), &cursor);
        int x = x0 + cursor.col * cell_width, y = px(T_PAD + cursor.row * T_LINE_H + 15);
        RECT rect = {x,y,x+cell_width,y+px(2)};
        HBRUSH brush = CreateSolidBrush(T_FG);
        if (brush) { FillRect(dc, &rect, brush); DeleteObject(brush); }
    }
    if (scroll_back) {
        if (ui_font) SelectObject(dc, ui_font);
        GdiTextT(client(w).w - T_SCROLLBACK_LABEL_RIGHT, T_SCROLLBACK_LABEL_TOP,
                 "(scrolled back)", T_DIM);
    }
    SelectObject(dc, old);
    EndPaint(w, &ps);
}

static bool copy_selection(HWND w)
{
    TextPoint first, end;
    if (!selection_bounds(&first, &end) || !OpenClipboard(w)) return false;
    SIZE_T capacity = (SIZE_T)(end.row - first.row + 1) *
                     (dimensions.X * VTERM_MAX_CHARS_PER_CELL * 2 + 2) + 1;
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, capacity * sizeof(WCHAR));
    WCHAR *text = data ? GlobalLock(data) : NULL;
    bool copied = false;
    if (text) {
        SIZE_T length = 0;
        for (int row = first.row; row <= end.row; ++row) {
            int a = row == first.row ? first.col : 0;
            int b = row == end.row ? end.col : dimensions.X;
            while (b > a && !cell_at(row, b - 1).chars[0]) --b;
            for (int col = a; col < b; ++col) {
                VTermScreenCell cell = cell_at(row, col);
                if (!cell.width || cell.chars[0] == UINT32_MAX) continue;
                if (!cell.chars[0]) text[length++] = ' ';
                for (unsigned i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell.chars[i]; ++i)
                    length += append_char(text + length, cell.chars[i]);
            }
            if (row < end.row) { text[length++] = '\r'; text[length++] = '\n'; }
        }
        text[length] = 0;
        GlobalUnlock(data);
        copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data);
    }
    if (data && !copied) GlobalFree(data);
    CloseClipboard();
    if (copied) reset_selection();
    InvalidateRect(w, NULL, FALSE);
    return copied;
}

static void paste(HWND w)
{
    if (!OpenClipboard(w)) return;
    HGLOBAL data = GetClipboardData(CF_UNICODETEXT);
    const WCHAR *text = data ? GlobalLock(data) : NULL;
    WCHAR input[8192];
    SIZE_T count = 0;
    if (text) {
        SIZE_T capacity = GlobalSize(data) / sizeof(*text);
        while (count < capacity && count < sizeof(input) / sizeof(*input) && text[count]) {
            input[count] = text[count];
            ++count;
        }
        GlobalUnlock(data);
    }
    CloseClipboard();
    reset_selection();
    scroll_back = 0;
    if (count) vterm_keyboard_start_paste(term);
    for (SIZE_T i = 0; i < count; ++i) {
        uint32_t c = input[i];
        if (c == '\r' && i + 1 < count && input[i + 1] == '\n') continue;
        if (c == '\r' || c == '\n') {
            vterm_keyboard_key(term, VTERM_KEY_ENTER, VTERM_MOD_NONE);
            continue;
        }
        if (c == '\t') c = ' ';
        if (c < ' ') continue;
        if (c >= 0xd800 && c <= 0xdbff && i + 1 < count && input[i + 1] >= 0xdc00 && input[i + 1] <= 0xdfff)
            c = 0x10000 + ((c - 0xd800) << 10) + (input[++i] - 0xdc00);
        else if (c >= 0xd800 && c <= 0xdfff) c = 0xfffd;
        vterm_keyboard_unichar(term, c, VTERM_MOD_NONE);
    }
    if (count) vterm_keyboard_end_paste(term);
    InvalidateRect(w, NULL, FALSE);
}

static void mouse(HWND w, UINT msg, LPARAM point)
{
    if (!term || !cell_width) return;
    int x = (short)LOWORD(point), y = (short)HIWORD(point);
    TextPoint here = {
        first_row() + clamp((logical(y) - T_PAD) / T_LINE_H, 0, dimensions.Y - 1),
        clamp((x - px(T_PAD) + cell_width / 2) / cell_width, 0, dimensions.X),
    };
    if (msg == WM_LBUTTONDOWN) {
        selecting = true;
        anchor = selection_end = here;
        SetCapture(w);
    } else if (msg == WM_LBUTTONDBLCLK) {
        selecting = false;
        selection_end = anchor = here;
        while (anchor.col > 0) {
            uint32_t before = cell_at(here.row, anchor.col - 1).chars[0];
            if (!before || before == ' ') break;
            --anchor.col;
        }
        while (selection_end.col < dimensions.X) {
            uint32_t at = cell_at(here.row, selection_end.col).chars[0];
            if (!at || at == ' ') break;
            ++selection_end.col;
        }
    } else if (selecting) {
        selection_end = here;
    }
    if (msg == WM_LBUTTONUP) {
        selecting = false;
        if (GetCapture() == w) ReleaseCapture();
    }
    InvalidateRect(w, NULL, FALSE);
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
    case WM_KEYDOWN: {
        suppressed_character = 0;
        bool control = GetKeyState(VK_CONTROL) < 0;
        bool shift = GetKeyState(VK_SHIFT) < 0;
        if (term && control && wp == 'C') {
            bool copied = copy_selection(w);
            if (copied || shift) {
                suppressed_character = 3;
                return 0;
            }
        }
        if (term && ((control && wp == 'V') || (shift && wp == VK_INSERT))) {
            paste(w);
            suppressed_character = 22;
            return 0;
        }
        if (!alternate_screen && (wp == VK_PRIOR || wp == VK_NEXT) &&
            (scroll_back || shift || wp == VK_PRIOR)) {
            scroll_view(w, (wp == VK_PRIOR ? 1 : -1) * dimensions.Y);
            return 0;
        }
        if (send_key(wp)) {
            if (scroll_back) scroll_view(w, -scroll_back);
            reset_selection();
            return 0;
        }
        break;
    }
    case WM_CHAR:
        if (!suppressed_character || wp != (WPARAM)suppressed_character) {
            if (scroll_back) scroll_view(w, -scroll_back);
            reset_selection();
            send_character(wp);
        }
        suppressed_character = 0;
        return 0;
    case WM_MOUSEWHEEL:
        scroll_view(w, 3 * (short)HIWORD(wp) / WHEEL_DELTA);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONUP:
    case WM_MOUSEMOVE:
        mouse(w, msg, lp);
        return 0;
    case WM_RBUTTONUP:
        if (term && !copy_selection(w)) paste(w);
        return 0;
    case WM_CAPTURECHANGED:
        selecting = false;
        return 0;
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
        .style = CS_DBLCLKS,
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
    if (!open_requested_session((COORD){80,25}) || !SetTimer(w, 1, 20, NULL)) {
        DestroyWindow(w);
        close_session();
        if (font) DeleteObject(font);
        if (ui_font) DeleteObject(ui_font);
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
    if (ui_font) DeleteObject(ui_font);
    return result < 0;
}
