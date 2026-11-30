/* Notepad owns its document state and paints its client into a USER32 window. */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <shellapi.h>

typedef struct { int x, y, w, h; } GdiRect;
typedef COLORREF GdiColor;
#define NP_RECT(x, y, w, h) ((GdiRect){(x), (y), (w), (h)})
#define GDI_C RGB

#include "../../include/nova_wm_notepad.h"
#include "../../kernel/apps/notepad_model.h"

#define UI_PANEL RGB(0x20, 0x20, 0x20)
#define UI_CARD RGB(0x2F, 0x2F, 0x2F)
#define UI_LINE RGB(0x3A, 0x3A, 0x3A)
#define UI_TEXT RGB(0xFF, 0xFF, 0xFF)
#define UI_TEXT2 RGB(0xC5, 0xC5, 0xC5)
#define UI_TEXT3 RGB(0x8A, 0x8A, 0x8A)
#define UI_ACCENT RGB(0x4C, 0xC2, 0xFF)
#define NP_BG RGB(0x1F, 0x1F, 0x1F)

typedef struct {
    NotepadModel model;
    bool dirty, readonly, selecting;
    char path[MAX_PATH];
    char status[NOVA_WM_NOTEPAD_STATUS_MAX];
} Notepad;

/* One GUI thread and one viewport per process. The shared painter uses
 * logical units and the current BeginPaint DC for the duration of WM_PAINT. */
static Notepad document;
static HDC paint_dc;
static HFONT mono, ui;
static RECT paint_clip;
static UINT dpi = 96;

static int device(int n) { return MulDiv(n, dpi, 96); }
static int logical(int n) { return MulDiv(n, 96, dpi); }

static RECT device_rect(GdiRect r)
{
    return (RECT){device(r.x), device(r.y), device(r.x+r.w), device(r.y+r.h)};
}

static GdiRect client_rect(HWND w)
{
    RECT r;
    GetClientRect(w, &r);
    return NP_RECT(0, 0, logical(r.right), logical(r.bottom));
}

static void GdiFillRect(GdiRect r, GdiColor color)
{
    RECT rect = device_rect(r);
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return;
    FillRect(paint_dc, &rect, brush);
    DeleteObject(brush);
}

static void GdiAlphaFill(GdiRect r, GdiColor color, int opacity)
{
    /* The document text area has a solid fill. Blend the selection onto
     * that fill before the text is painted over it. */
    int bg = GetRValue(NP_BG) * (255 - opacity);
    GdiFillRect(r, RGB((GetRValue(color) * opacity + bg) / 255,
                       (GetGValue(color) * opacity + bg) / 255,
                       (GetBValue(color) * opacity + bg) / 255));
}

static void GdiSetClip(GdiRect r)
{
    RECT clip = device_rect(r);
    SelectClipRgn(paint_dc, NULL);
    IntersectClipRect(paint_dc, paint_clip.left, paint_clip.top, paint_clip.right, paint_clip.bottom);
    IntersectClipRect(paint_dc, clip.left, clip.top, clip.right, clip.bottom);
}

static void text_out(HFONT font, int x, int y, const char *s, int len, GdiColor color)
{
    HGDIOBJ old = SelectObject(paint_dc, font);
    SetTextColor(paint_dc, color);
    TextOutA(paint_dc, device(x), device(y), s, len);
    SelectObject(paint_dc, old);
}

static void GdiTextT(int x, int y, const char *s, GdiColor color)
{
    text_out(ui, x, y, s, (int)strlen(s), color);
}

static void GdiTextMonoN(int x, int y, const char *s, int len, GdiColor color)
{
    text_out(mono, x, y, s, len, color);
}

static int mono_cell = 8 * 256;
static int GdiMonoCellW256(void) { return mono_cell; }

#include "../../kernel/apps/notepad_painter.inc"
#include "../../kernel/apps/notepad_edit.inc"

static void draw_button(GdiRect r, const char *label, bool primary)
{
    RECT rect = device_rect(r);
    HBRUSH brush = CreateSolidBrush(primary ? UI_ACCENT : UI_CARD);
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(0x3E, 0x3E, 0x3E));
    if (brush && pen) {
        HGDIOBJ old_brush = SelectObject(paint_dc, brush);
        HGDIOBJ old_pen = SelectObject(paint_dc, pen);
        RoundRect(paint_dc, rect.left, rect.top, rect.right, rect.bottom, device(12), device(12));
        SelectObject(paint_dc, old_pen);
        SelectObject(paint_dc, old_brush);
    }
    if (pen) DeleteObject(pen);
    if (brush) DeleteObject(brush);
    HGDIOBJ old_font = SelectObject(paint_dc, ui);
    SetTextColor(paint_dc, primary ? RGB(0, 0, 0) : UI_TEXT);
    DrawTextA(paint_dc, label, -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(paint_dc, old_font);
}

static void update_fonts(HWND window)
{
    UINT new_dpi = GetDpiForWindow(window);
    dpi = new_dpi ? new_dpi : 96;
    if (mono) DeleteObject(mono);
    if (ui) DeleteObject(ui);
    mono = CreateFontW(-device(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       0, 0, ANTIALIASED_QUALITY,
                       FIXED_PITCH, L"Cascadia Mono");
    ui = CreateFontW(-device(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                     0, 0, ANTIALIASED_QUALITY,
                     DEFAULT_PITCH, L"Inter");
    HDC dc = GetDC(window);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, mono);
        SIZE extent;
        if (GetTextExtentPoint32A(dc, "M", 1, &extent) && extent.cx > 0)
            mono_cell = MulDiv(extent.cx, 96 * 256, dpi);
        SelectObject(dc, old);
        ReleaseDC(window, dc);
    }
}

static const char *filename(const char *path)
{
    const char *base = path;
    for (; *path; ++path) if (*path == '\\' || *path == '/') base = path + 1;
    return base;
}

static void update_title(HWND window, const Notepad *n)
{
    char title[MAX_PATH + 16];
    snprintf(title, sizeof(title), "%s%s - Notepad", n->dirty ? "*" : "",
             n->path[0] ? filename(n->path) : "Untitled");
    SetWindowTextA(window, title);
}

static bool load_file(Notepad *n, const char *name)
{
    DWORD length = GetFullPathNameA(name, sizeof(n->path), n->path, NULL);
    if (!length || length >= sizeof(n->path)) return false;
    HANDLE file = CreateFileA(n->path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    DWORD bytes;
    bool ok = GetFileSizeEx(file, &size) &&
              ReadFile(file, n->model.text, NOTEPAD_TEXT_MAX, &bytes, NULL);
    CloseHandle(file);
    if (!ok) return false;
    n->model.len = bytes;
    n->readonly = size.QuadPart > NOTEPAD_TEXT_MAX;
    if (n->readonly) strcpy(n->status, "Too large to edit: showing the first 64 KB (read-only)");
    WCHAR path[MAX_PATH];
    if (MultiByteToWideChar(CP_UTF8, 0, n->path, -1, path, MAX_PATH))
        SHAddToRecentDocs(SHARD_PATHW, path);
    return true;
}

static HANDLE create_untitled(char path[MAX_PATH])
{
    const char *folder = "C:\\Documents";
    DWORD attrs = GetFileAttributesA(folder);
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) folder = "C:";
    for (int i = 1; i < 100; ++i) {
        if (i == 1) snprintf(path, MAX_PATH, "%s\\Untitled.txt", folder);
        else snprintf(path, MAX_PATH, "%s\\Untitled (%d).txt", folder, i);
        HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) return h;
    }
    return INVALID_HANDLE_VALUE;
}

static bool write_document(HANDLE file, const NotepadModel *model)
{
    bool written = false;
    if (file != INVALID_HANDLE_VALUE) {
        DWORD bytes;
        written = WriteFile(file, model->text, model->len, &bytes, NULL) && bytes == model->len;
        CloseHandle(file);
    }
    return written;
}

static bool save_existing(const Notepad *n)
{
    char directory[MAX_PATH], temp[MAX_PATH];
    size_t length = (size_t)(filename(n->path) - n->path);
    memcpy(directory, n->path, length);
    directory[length] = 0;
    if (!GetTempFileNameA(directory, "nnp", 0, temp)) return false;
    HANDLE file = CreateFileA(temp, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (write_document(file, &n->model) && MoveFileExA(temp, n->path, MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileA(temp);
    return false;
}

static void save(HWND w, Notepad *n)
{
    if (n->readonly) {
        strcpy(n->status, "Read-only: file is too large to edit");
        return;
    }
    bool saved;
    if (n->path[0]) {
        saved = save_existing(n);
    } else {
        char path[MAX_PATH];
        HANDLE file = create_untitled(path);
        saved = write_document(file, &n->model);
        if (saved) strcpy(n->path, path);
        else if (file != INVALID_HANDLE_VALUE) DeleteFileA(path);
    }
    if (saved) {
        n->dirty = false;
        snprintf(n->status, sizeof(n->status), "Saved to %.54s", n->path);
    } else strcpy(n->status, "Could not save the file");
    update_title(w, n);
}

static void copy_selection(HWND w, Notepad *n, bool cut)
{
    UINT32 a, b;
    if (!NotepadSelection(&n->model, &a, &b) || !OpenClipboard(w)) return;
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, b - a + 1);
    char *text = data ? GlobalLock(data) : NULL;
    bool copied = false;
    if (text) {
        memcpy(text, n->model.text + a, b - a);
        text[b - a] = 0;
        GlobalUnlock(data);
        copied = EmptyClipboard() && SetClipboardData(CF_TEXT, data);
    }
    if (data && !copied) GlobalFree(data);
    CloseClipboard();
    if (!copied) return;
    if (cut) delete_selection(n);
    snprintf(n->status, sizeof(n->status), "%s %u characters", cut ? "Cut" : "Copied", b-a);
}

static void paste(HWND w, Notepad *n)
{
    if (n->readonly || !OpenClipboard(w)) return;
    HGLOBAL data = GetClipboardData(CF_TEXT);
    const char *text = data ? GlobalLock(data) : NULL;
    if (text) {
        SIZE_T size = GlobalSize(data);
        delete_selection(n);
        NotepadModel *model = &n->model;
        UINT32 length = 0, capacity = NOTEPAD_TEXT_MAX - model->len;
        for (SIZE_T i = 0; i < size && text[i] && length < capacity; ++i)
            if (text[i] != '\r') ++length;
        if (length) {
            char *at = model->text + model->caret;
            memmove(at + length, at, model->len - model->caret);
            for (SIZE_T i = 0; length && i < size && text[i]; ++i) {
                if (text[i] == '\r') continue;
                *at++ = text[i];
                --length;
                ++model->len;
                ++model->caret;
            }
            n->dirty = true;
        }
        n->model.anchor = n->model.caret;
        GlobalUnlock(data);
    } else strcpy(n->status, "The clipboard has no text");
    CloseClipboard();
}

static void finish_edit(HWND w, Notepad *n, bool vertical)
{
    NotepadModel *m = &n->model;
    if (!vertical) m->want_col = (int)(m->caret - NotepadLineStart(m, m->caret));
    NotepadKeepCaretVisible(m, client_rect(w));
    update_title(w, n);
    InvalidateRect(w, NULL, FALSE);
}

static bool key_down(HWND w, Notepad *n, WPARAM key)
{
    NotepadModel *m = &n->model;
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    bool shift = GetKeyState(VK_SHIFT) < 0;
    bool vertical = false;
    n->status[0] = 0;
    if (ctrl) {
        switch (key) {
        case 'S': save(w, n); break;
        case 'A': m->anchor = 0; m->caret = m->len; break;
        case 'C': copy_selection(w, n, false); break;
        case 'X': copy_selection(w, n, true); break;
        case 'V': paste(w, n); break;
        default: return false;
        }
    } else {
        UINT32 a, b;
        bool selection = NotepadSelection(m, &a, &b);
        switch (key) {
        case VK_LEFT:  m->caret = !shift && selection ? a : m->caret - (m->caret > 0); break;
        case VK_RIGHT: m->caret = !shift && selection ? b : m->caret + (m->caret < m->len); break;
        case VK_HOME: m->caret = NotepadLineStart(m, m->caret); break;
        case VK_END: m->caret = NotepadLineEnd(m, m->caret); break;
        case VK_UP:
        case VK_DOWN:
        case VK_PRIOR:
        case VK_NEXT: {
            int direction = key == VK_UP || key == VK_PRIOR ? -1 : 1;
            int lines = key == VK_PRIOR || key == VK_NEXT ? NotepadVisibleLines(client_rect(w)) : 1;
            for (int i = 0; i < lines; ++i) NotepadMoveVertical(m, direction);
            vertical = true;
            break;
        }
        case VK_DELETE:
            if (selection) delete_selection(n);
            else if (m->caret < m->len) erase(n, m->caret, 1);
            shift = false;
            break;
        default: return false;
        }
        if (!shift) m->anchor = m->caret;
    }
    finish_edit(w, n, vertical);
    return true;
}

static void character(HWND w, Notepad *n, WPARAM key)
{
    NotepadModel *m = &n->model;
    if (n->readonly) return;
    char ch = key == '\r' ? '\n' : (char)key;
    n->status[0] = 0;
    if (key == '\b') {
        UINT32 a, b;
        if (NotepadSelection(m, &a, &b)) delete_selection(n);
        else if (m->caret) erase(n, --m->caret, 1);
    } else if (key == '\t' || key == '\r' || (key >= ' ' && key <= '~')) {
        delete_selection(n);
        if (key == '\t') insert(n, "    ", 4);
        else insert(n, &ch, 1);
    } else return;
    m->anchor = m->caret;
    finish_edit(w, n, false);
}

static bool hit(GdiRect r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static bool word_char(char c)
{
    return (c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z') || c == '_';
}

static void mouse(HWND w, Notepad *n, UINT msg, WPARAM keys, LPARAM point)
{
    int x = logical((short)LOWORD(point)), y = logical((short)HIWORD(point));
    GdiRect c = client_rect(w);
    NotepadModel *m = &n->model;
    if (msg == WM_LBUTTONUP) {
        bool selecting = n->selecting;
        n->selecting = false;
        if (GetCapture() == w) ReleaseCapture();
        if (selecting) return;
        NotepadToolbar bar = NotepadToolbarLayout(c);
        if (hit(bar.save, x, y)) save(w, n);
        else if (hit(bar.copy, x, y)) copy_selection(w, n, false);
        else if (hit(bar.paste, x, y)) paste(w, n);
        else return;
    } else if (y >= NP_BAR_H && (msg != WM_MOUSEMOVE || n->selecting)) {
        NotepadPlaceCaret(m, c, x, y);
        if (msg != WM_MOUSEMOVE) {
            if (!(keys & MK_SHIFT)) m->anchor = m->caret;
            n->selecting = true;
            SetCapture(w);
        }
        if (msg == WM_LBUTTONDBLCLK) {
            UINT32 a = m->caret, b = a;
            while (a && word_char(m->text[a-1])) --a;
            while (b < m->len && word_char(m->text[b])) ++b;
            m->anchor = a;
            m->caret = b;
        }
    } else return;
    finish_edit(w, n, false);
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    Notepad *n = &document;
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        paint_dc = BeginPaint(w, &ps);
        paint_clip = ps.rcPaint;
        SetBkMode(paint_dc, TRANSPARENT);
        GdiRect bounds = client_rect(w);
        GdiFillRect(bounds, NP_BG);
        NotepadPaint(&n->model, bounds, GetActiveWindow() == w, n->status, draw_button, snprintf);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_KEYDOWN:
        if (key_down(w, n, wp)) return 0;
        break;
    case WM_CHAR:
        character(w, n, wp);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_MOUSEMOVE:
        mouse(w, n, msg, wp, lp);
        return 0;
    case WM_CAPTURECHANGED:
        n->selecting = false;
        return 0;
    case WM_DPICHANGED: {
        RECT *rect = (RECT *)lp;
        update_fonts(w);
        SetWindowPos(w, NULL, rect->left, rect->top, rect->right-rect->left,
                     rect->bottom-rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
    case WM_ACTIVATE:
        NotepadKeepCaretVisible(&n->model, client_rect(w));
        InvalidateRect(w, NULL, FALSE);
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

int main(int argc, char **argv)
{
    static char text[NOTEPAD_TEXT_MAX];
    document.model.text = text;
    if (argc > 1 && !load_file(&document, argv[1])) return 1;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleA(NULL);
    WNDCLASSA cls = {
        .style = CS_DBLCLKS,
        .lpfnWndProc = window_proc,
        .hInstance = instance,
        .hCursor = LoadCursorA(NULL, IDC_ARROW),
        .lpszClassName = "NovaNotepad",
    };
    if (!RegisterClassA(&cls)) return 1;
    DWORD style = WS_OVERLAPPEDWINDOW;
    UINT system_dpi = GetDpiForSystem();
    if (system_dpi) dpi = system_dpi;
    RECT frame = {0, 0, device(700), device(460)};
    AdjustWindowRectExForDpi(&frame, style, FALSE, 0, dpi);
    HWND window = CreateWindowExA(0, cls.lpszClassName, "Notepad", style, CW_USEDEFAULT, CW_USEDEFAULT,
                                   frame.right-frame.left, frame.bottom-frame.top, NULL, NULL, instance, NULL);
    if (!window) return 1;
    update_fonts(window);
    update_title(window, &document);
    ShowWindow(window, SW_SHOW);
    UpdateWindow(window);
    MSG message;
    BOOL received;
    while ((received = GetMessageA(&message, NULL, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageA(&message);
    }
    if (mono) DeleteObject(mono);
    if (ui) DeleteObject(ui);
    return received < 0;
}
