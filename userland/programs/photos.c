/* The Photos process owns its directory, decoded images and HWND. */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <shellapi.h>

#include "native_window_paint.h"
#include "explorer/icon_set.h"
#include "fileexplorer/directory.h"

#define PHOTOS_RECT NATIVE_RECT
#include "../../kernel/apps/photos_view.h"

typedef struct GpImage GpImage;
typedef struct GpGraphics GpGraphics;
typedef struct {
    UINT32 version;
    void *debug;
    BOOL suppress_background_thread, suppress_external_codecs;
} GdiplusStartupInput;

LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR, int *);
INT WINAPI GdiplusStartup(ULONG_PTR *, const GdiplusStartupInput *, void *);
void WINAPI GdiplusShutdown(ULONG_PTR);
INT WINAPI GdipLoadImageFromFile(LPCWSTR, GpImage **);
INT WINAPI GdipGetImageWidth(GpImage *, UINT *);
INT WINAPI GdipGetImageHeight(GpImage *, UINT *);
INT WINAPI GdipDisposeImage(GpImage *);
INT WINAPI GdipCreateFromHDC(HDC, GpGraphics **);
INT WINAPI GdipDrawImageRectI(GpGraphics *, GpImage *, INT, INT, INT, INT);
INT WINAPI GdipDeleteGraphics(GpGraphics *);

static GdiRect GdiClipRect(void) { return active_clip; }

static void UiPaintButton(GdiRect r, const char *label, bool primary)
{
    GdiRoundRect(r, 6, primary ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
    if (!primary) GdiRoundBorderAlpha(r, 6, GDI_WHITE, 18);
    GdiTextCenter(r.x, r.y + (r.h - GDI_FONT_H) / 2, r.w, label,
                  primary ? RGB(0,0,0) : UI_TEXT);
}

#include "../../kernel/apps/photos_chrome.inc"

typedef struct {
    GpImage *image;
    HICON icon;
    UINT width, height;
    bool cursor;
} Picture;

static ExplorerDirectory gallery;
static const WCHAR *const pictures_folder = L"C:\\Pictures";
static Picture selected;
static int selected_index = -1, gallery_top;
static struct { SIZE_T index; bool valid; Picture picture; } thumbs[32];
static WCHAR icon_set[MAX_PATH] = L"Beam";
static HICON gallery_icon;
static int gallery_icon_size;
enum { GALLERY_ICON_TIMER = 1 };

static bool suffix(const WCHAR *name, const WCHAR *extension)
{
    size_t length = wcslen(name), suffix_length = wcslen(extension);
    return length >= suffix_length &&
           CompareStringOrdinal(name + length - suffix_length, -1, extension, -1, TRUE) == CSTR_EQUAL;
}

static bool supported(const WCHAR *name)
{
    return suffix(name, L".png") || suffix(name, L".ico") || suffix(name, L".cur");
}

static void dispose(Picture *p)
{
    if (p->image) GdipDisposeImage(p->image);
    if (p->icon) {
        if (p->cursor) DestroyCursor((HCURSOR)p->icon);
        else DestroyIcon(p->icon);
    }
    *p = (Picture){0};
}

static Picture load_picture(const WCHAR *path)
{
    Picture p = {0};
    if (suffix(path, L".png")) {
        if (GdipLoadImageFromFile(path, &p.image) == 0 &&
            GdipGetImageWidth(p.image, &p.width) == 0 &&
            GdipGetImageHeight(p.image, &p.height) == 0 && p.width && p.height) return p;
        dispose(&p);
        return p;
    }
    p.cursor = suffix(path, L".cur");
    p.icon = (HICON)LoadImageW(NULL, path, p.cursor ? IMAGE_CURSOR : IMAGE_ICON, 0, 0, LR_LOADFROMFILE);
    ICONINFO icon;
    if (!p.icon || !GetIconInfo(p.icon, &icon)) {
        dispose(&p);
        return p;
    }
    BITMAP bitmap;
    HBITMAP pixels = icon.hbmColor ? icon.hbmColor : icon.hbmMask;
    if (pixels && GetObjectW(pixels, sizeof(bitmap), &bitmap)) {
        p.width = bitmap.bmWidth;
        p.height = icon.hbmColor ? bitmap.bmHeight : bitmap.bmHeight / 2;
    }
    if (icon.hbmColor) DeleteObject(icon.hbmColor);
    if (icon.hbmMask) DeleteObject(icon.hbmMask);
    if (!p.width || !p.height) dispose(&p);
    return p;
}

static void name_utf8(char *text, size_t capacity, const WCHAR *name)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, text, (int)capacity, NULL, NULL))
        snprintf(text, capacity, "?");
}

static void load_gallery(const WCHAR *folder)
{
    if (ExplorerReadDirectory(&gallery, folder)) {
        SIZE_T kept = 0;
        for (SIZE_T i = 0; i < gallery.count; ++i) {
            ExplorerEntry *entry = &gallery.entries[i];
            if (!(entry->attributes & FILE_ATTRIBUTE_DIRECTORY) && supported(entry->name))
                gallery.entries[kept++] = *entry;
        }
        gallery.count = kept;
    }
    for (unsigned i = 0; i < sizeof(thumbs)/sizeof(*thumbs); ++i) {
        dispose(&thumbs[i].picture);
        thumbs[i].valid = false;
    }
    gallery_top = 0;
}

static const Picture *thumbnail(SIZE_T index)
{
    unsigned slot = index % (sizeof(thumbs)/sizeof(*thumbs));
    if (!thumbs[slot].valid || thumbs[slot].index != index) {
        dispose(&thumbs[slot].picture);
        WCHAR path[MAX_PATH];
        if (ExplorerJoinPath(path, gallery.path, gallery.entries[index].name))
            thumbs[slot].picture = load_picture(path);
        thumbs[slot].index = index;
        thumbs[slot].valid = true;
    }
    return &thumbs[slot].picture;
}

static bool refresh_gallery_icon(void)
{
    int size = px(NOVA_WM_PHOTOS_THUMB_SIDE);
    if (!ShellIconSetTrack(icon_set) && size == gallery_icon_size) return false;
    gallery_icon_size = size;
    HICON icon = ShellIconSetStock(icon_set, SHELL_ICON_BEAM_DIR L"\\file.ico", size);
    if (!icon) return false;
    if (gallery_icon) DestroyIcon(gallery_icon);
    gallery_icon = icon;
    return true;
}

static void draw_picture(const Picture *p, GdiRect area, bool enlarge)
{
    if (!p->width || !p->height || area.w <= 0 || area.h <= 0) return;
    int width = px(area.w), height = px(area.h);
    SIZE_T source_width = p->width, source_height = p->height;
    int zoom = 1;
    if (enlarge) {
        while (((SIZE_T)zoom + 1) * source_width <= (SIZE_T)width &&
               ((SIZE_T)zoom + 1) * source_height <= (SIZE_T)height &&
               ((SIZE_T)zoom + 1) * source_width <= (SIZE_T)px(256)) ++zoom;
    }
    if (zoom > 1) {
        width = (int)(source_width * zoom);
        height = (int)(source_height * zoom);
    } else if ((SIZE_T)width * source_height > (SIZE_T)height * source_width) {
        width = MulDiv(height, p->width, p->height);
    } else {
        height = MulDiv(width, p->height, p->width);
    }
    if (width < 1 || height < 1) return;
    int x = px(area.x) + (px(area.w) - width) / 2;
    int y = px(area.y) + (px(area.h) - height) / 2;
    if (p->icon) {
        DrawIconEx(dc, x, y, p->icon, width, height, 0, NULL, DI_NORMAL);
    } else if (p->image) {
        GpGraphics *graphics = NULL;
        if (GdipCreateFromHDC(dc, &graphics) == 0) {
            GdipDrawImageRectI(graphics, p->image, x, y, width, height);
            GdipDeleteGraphics(graphics);
        }
    }
}

static void paint(HWND w)
{
    PAINTSTRUCT ps;
    dc = BeginPaint(w, &ps);
    update = ps.rcPaint;
    GdiRect c = client(w);
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    GdiSetClip(c);
    GdiFillRect(c, UI_BG);
    char title[MAX_PATH * 3];
    if (selected_index < 0) {
        name_utf8(title, sizeof(title), gallery.path[0] ? gallery.path : pictures_folder);
        PhotosPaintToolbar(c, title, NULL);
        GdiRect area = PhotosGalleryArea(c);
        GdiSetClip(area);
        int columns = PhotosColumns(c);
        SIZE_T first = (SIZE_T)gallery_top * columns;
        SIZE_T visible = (SIZE_T)PhotosGalleryRows(area) * columns;
        bool icon_checked = false;
        for (SIZE_T i = first; i < gallery.count && i - first < visible; ++i) {
            GdiRect tile = PhotosTile(area, (int)((i-first)/columns), (int)((i-first)%columns));
            PhotosPaintTile(tile);
            int thumb = NOVA_WM_PHOTOS_THUMB_SIDE;
            GdiRect image = PHOTOS_RECT(tile.x + (tile.w - thumb) / 2, tile.y + 12, thumb, thumb);
            const Picture *picture = thumbnail(i);
            if (picture->width && picture->height) draw_picture(picture, image, false);
            else {
                if (!icon_checked) {
                    refresh_gallery_icon();
                    icon_checked = true;
                }
                if (gallery_icon)
                    DrawIconEx(dc, px(image.x), px(image.y), gallery_icon, px(thumb), px(thumb), 0, NULL, DI_NORMAL);
            }
            name_utf8(title, sizeof(title), gallery.entries[i].name);
            PhotosPaintTileLabel(tile, title);
        }
        if (!gallery.count) PhotosPaintGalleryEmpty(area);
    } else {
        const WCHAR *name = gallery.entries[selected_index].name;
        name_utf8(title, sizeof(title), name);
        char info[48] = "";
        if (selected.width && selected.height) {
            const char *type = suffix(name, L".png") ? "PNG image" : suffix(name, L".cur") ? "Cursor" : "Icon";
            snprintf(info, sizeof(info), "%s  -  %u x %u", type, selected.width, selected.height);
        }
        PhotosPaintToolbar(c, title, info);
        GdiRect image = PhotosImageArea(c, false);
        if (image.w > 0 && image.h > 0) {
            GdiSetClip(image);
            PhotosPaintChecker(image);
            if (selected.width && selected.height)
                draw_picture(&selected, PHOTOS_RECT(image.x+16, image.y+16, image.w-32, image.h-32), true);
            else PhotosPaintImageError(image, true);
        }
    }
    SelectObject(dc, old);
    EndPaint(w, &ps);
}

static void select_picture(HWND w, int index)
{
    dispose(&selected);
    selected_index = index;
    if (index >= 0) {
        const WCHAR *name = gallery.entries[index].name;
        WCHAR path[MAX_PATH];
        if (ExplorerJoinPath(path, gallery.path, name)) {
            selected = load_picture(path);
            if (selected.width && selected.height) SHAddToRecentDocs(SHARD_PATHW, path);
        }
        WCHAR title[MAX_PATH + 12];
        swprintf(title, sizeof(title)/sizeof(*title), L"%ls - Photos", name);
        SetWindowTextW(w, title);
    } else SetWindowTextW(w, L"Pictures - Photos");
    InvalidateRect(w, NULL, FALSE);
}

static void step(HWND w, int direction)
{
    int count = (int)gallery.count;
    if (selected_index >= 0 && count > 1)
        select_picture(w, (selected_index + direction + count) % count);
}

static bool hit(GdiRect r, int x, int y)
{
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

static void mouse(HWND w, LPARAM position)
{
    int x = logical((short)LOWORD(position)), y = logical((short)HIWORD(position));
    GdiRect c = client(w);
    if (selected_index >= 0) {
        if (hit(PhotosGalleryButton(), x, y)) select_picture(w, -1);
        else if (hit(PhotosPrevButton(c), x, y)) step(w, -1);
        else if (hit(PhotosNextButton(c), x, y)) step(w, 1);
        return;
    }
    GdiRect area = PhotosGalleryArea(c);
    if (x < 16 || y < area.y + 16) return;
    int col = (x - 16) / PHOTOS_TILE, row = (y - area.y - 16) / PHOTOS_TILE;
    int columns = PhotosColumns(c);
    SIZE_T index = (SIZE_T)(gallery_top + row) * columns + col;
    if (col < columns && index < gallery.count && hit(PhotosTile(area, row, col), x, y))
        select_picture(w, (int)index);
}

static void fonts(HWND w)
{
    UINT current = GetDpiForWindow(w);
    dpi = current ? current : 96;
    if (font) DeleteObject(font);
    font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       0, 0, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Inter");
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: paint(w); return 0;
    case WM_LBUTTONUP: mouse(w, lp); return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { select_picture(w, -1); return 0; }
        if (wp == VK_LEFT || wp == VK_RIGHT) { step(w, wp == VK_LEFT ? -1 : 1); return 0; }
        break;
    case WM_MOUSEWHEEL:
        if (selected_index < 0) {
            int cols = PhotosColumns(client(w));
            int last = gallery.count ? (int)(gallery.count-1)/cols : 0;
            int next = gallery_top - (short)HIWORD(wp)/WHEEL_DELTA;
            gallery_top = next < 0 ? 0 : next > last ? last : next;
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        fonts(w);
        SetWindowPos(w, NULL, r->left, r->top, r->right-r->left, r->bottom-r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (selected_index < 0 && gallery_icon && refresh_gallery_icon()) InvalidateRect(w, NULL, FALSE);
        break;
    case WM_TIMER:
        if (wp == GALLERY_ICON_TIMER) {
            if (selected_index < 0 && gallery_icon && refresh_gallery_icon()) InvalidateRect(w, NULL, FALSE);
            return 0;
        }
        break;
    case WM_SIZE: InvalidateRect(w, NULL, FALSE); break;
    case WM_DESTROY: KillTimer(w, GALLERY_ICON_TIMER); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

int main(void)
{
    GdiplusStartupInput input = {.version = 1};
    ULONG_PTR gdip;
    if (GdiplusStartup(&gdip, &input, NULL) != 0) return 1;

    int argc;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int initial = -1;
    WCHAR path[MAX_PATH];
    DWORD length = argv && argc > 1 ? GetFullPathNameW(argv[1], MAX_PATH, path, NULL) : 0;
    if (length && length < MAX_PATH && supported(path)) {
        WCHAR folder[MAX_PATH];
        wcscpy(folder, path);
        ExplorerParentPath(folder);
        load_gallery(folder);
        const WCHAR *name = wcsrchr(path, L'\\');
        if (name) {
            for (SIZE_T i = 0; i < gallery.count; ++i) {
                if (CompareStringOrdinal(name+1, -1, gallery.entries[i].name, -1, TRUE) != CSTR_EQUAL) continue;
                initial = (int)i;
                break;
            }
        }
    } else load_gallery(pictures_folder);
    if (argv) LocalFree(argv);

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {
        .lpfnWndProc = window_proc, .hInstance = instance,
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)), .lpszClassName = L"NovaPhotos",
    };
    if (!RegisterClassW(&cls)) return 1;
    UINT system_dpi = GetDpiForSystem();
    if (system_dpi) dpi = system_dpi;
    RECT frame = {0, 0, px(760), px(540)};
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    HWND w = CreateWindowExW(0, cls.lpszClassName, L"Photos", WS_OVERLAPPEDWINDOW,
                            CW_USEDEFAULT, CW_USEDEFAULT, frame.right-frame.left, frame.bottom-frame.top,
                            NULL, NULL, instance, NULL);
    if (!w) return 1;
    fonts(w);
    SetTimer(w, GALLERY_ICON_TIMER, 1000, NULL);
    select_picture(w, initial);
    ShowWindow(w, SW_SHOW);
    UpdateWindow(w);
    MSG msg;
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (font) DeleteObject(font);
    if (gallery_icon) DestroyIcon(gallery_icon);
    dispose(&selected);
    for (unsigned i = 0; i < sizeof(thumbs)/sizeof(*thumbs); ++i) dispose(&thumbs[i].picture);
    ExplorerFreeDirectory(&gallery);
    GdiplusShutdown(gdip);
    return result < 0;
}
