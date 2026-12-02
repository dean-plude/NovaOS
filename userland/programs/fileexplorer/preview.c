/* Preview assets are decoded and owned by File Explorer. */
#include "preview.h"
#include "icons.h"
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>
#include "../../../include/nova_wallpaper_theme.h"

typedef struct GpGraphics GpGraphics;
typedef struct {
    UINT32 version;
    void *debug;
    BOOL suppress_background_thread, suppress_external_codecs;
} GdiplusStartupInput;

#define GDIP __declspec(dllimport)
GDIP INT WINAPI GdiplusStartup(ULONG_PTR *, const GdiplusStartupInput *, void *);
GDIP void WINAPI GdiplusShutdown(ULONG_PTR);
GDIP INT WINAPI GdipLoadImageFromFile(LPCWSTR, GpImage **);
GDIP INT WINAPI GdipGetImageWidth(GpImage *, UINT *);
GDIP INT WINAPI GdipGetImageHeight(GpImage *, UINT *);
GDIP INT WINAPI GdipDisposeImage(GpImage *);
GDIP INT WINAPI GdipCreateFromHDC(HDC, GpGraphics **);
GDIP INT WINAPI GdipDrawImageRectI(GpGraphics *, GpImage *, INT, INT, INT, INT);
GDIP INT WINAPI GdipDeleteGraphics(GpGraphics *);
GDIP INT WINAPI GdipCreateHBITMAPFromBitmap(GpImage *, HBITMAP *, DWORD);

static ULONG_PTR gdiplus;

bool ExplorerPreviewIsAurora(void)
{
    char theme[32] = {0};
    DWORD size = sizeof(theme);
    LSTATUS error = RegGetValueA(HKEY_CURRENT_USER, "Software\\NovaOS\\Personalization", "Theme",
                                 RRF_RT_REG_SZ, NULL, theme, &size);
    if (error == ERROR_SUCCESS) {
        theme[sizeof(theme) - 1] = 0;
        for (unsigned i = 0; i < NOVA_WM_WALLPAPER_THEME_COUNT; ++i)
            if (!lstrcmpiA(theme, nova_wallpaper_themes[i].name)) return i == NOVA_WM_WALLPAPER_AURORA;
    }
    return true;
}

static LPCWSTR file_extension(LPCWSTR path)
{
    LPCWSTR extension = wcsrchr(path, L'.');
    LPCWSTR separator = wcsrchr(path, L'\\');
    return extension && (!separator || extension > separator) ? extension : L"";
}

static const char *preview_type(LPCWSTR extension)
{
    static const struct { LPCWSTR extension; const char *type; } types[] = {
        {L".png", "PNG image"}, {L".ico", "Icon"}, {L".cur", "Cursor"}, {L".exe", "Application"},
        {L".com", "Application"}, {L".dll", "Application extension"},
        {L".msi", "Windows Installer Package"}, {L".msix", "App Package"}, {L".appx", "App Package"},
        {L".lnk", "Shortcut"}, {L".txt", "Text Document"}, {L".md", "Text Document"},
        {L".log", "Text Document"}, {L".ini", "Text Document"}, {L".c", "Text Document"},
        {L".h", "Text Document"},
    };
    for (unsigned i = 0; i < sizeof(types) / sizeof(*types); ++i)
        if (!lstrcmpiW(extension, types[i].extension)) return types[i].type;
    return "File";
}

static void directory_size(ExplorerPreview *preview, LPCWSTR path)
{
    WCHAR pattern[MAX_PATH];
    if (!ExplorerJoinPath(pattern, path, L"*")) return;
    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileW(pattern, &entry);
    if (search == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) snprintf(preview->size, sizeof(preview->size), "0 items");
        return;
    }
    SIZE_T count = 0;
    do {
        if (lstrcmpW(entry.cFileName, L".") && lstrcmpW(entry.cFileName, L"..")) ++count;
    } while (FindNextFileW(search, &entry));
    DWORD error = GetLastError();
    FindClose(search);
    if (error == ERROR_NO_MORE_FILES)
        snprintf(preview->size, sizeof(preview->size), "%llu items", (ULONGLONG)count);
}

static void file_size(ExplorerPreview *preview, ULONGLONG bytes)
{
    if (bytes < 1024) {
        snprintf(preview->size, sizeof(preview->size), "%llu bytes", bytes);
        return;
    }
    static const char *const units[] = {"KB", "MB", "GB"};
    ULONGLONG divisor = 1024;
    unsigned unit = 0;
    while (unit + 1 < sizeof(units) / sizeof(*units) && bytes / divisor >= 1024) {
        divisor *= 1024;
        ++unit;
    }
    ULONGLONG tenths = (bytes / divisor) * 10 + ((bytes % divisor) * 10 + divisor / 2) / divisor;
    snprintf(preview->size, sizeof(preview->size), "%llu.%llu %s", tenths / 10, tenths % 10, units[unit]);
}

static void read_png(ExplorerPreview *preview, LPCWSTR path)
{
    if (!gdiplus) {
        const GdiplusStartupInput input = {.version = 1};
        if (GdiplusStartup(&gdiplus, &input, NULL) != 0) return;
    }
    GpImage *image = NULL;
    if (GdipLoadImageFromFile(path, &image) == 0 && image &&
        GdipGetImageWidth(image, &preview->width) == 0 && GdipGetImageHeight(image, &preview->height) == 0 &&
        preview->width && preview->height) {
        preview->image = image;
        return;
    }
    if (image) GdipDisposeImage(image);
    preview->width = preview->height = 0;
}

static void read_icon(ExplorerPreview *preview, LPCWSTR path, bool cursor)
{
    HICON asset = LoadImageW(NULL, path, cursor ? IMAGE_CURSOR : IMAGE_ICON, 0, 0, LR_LOADFROMFILE);
    if (!asset) return;
    ICONINFO icon;
    if (GetIconInfo(asset, &icon)) {
        BITMAP bitmap;
        HBITMAP pixels = icon.hbmColor ? icon.hbmColor : icon.hbmMask;
        if (pixels && GetObjectW(pixels, sizeof(bitmap), &bitmap) == sizeof(bitmap)) {
            preview->width = bitmap.bmWidth;
            preview->height = icon.hbmColor ? bitmap.bmHeight : bitmap.bmHeight / 2;
        }
        if (icon.hbmColor) DeleteObject(icon.hbmColor);
        if (icon.hbmMask) DeleteObject(icon.hbmMask);
    }
    if (preview->width && preview->height) {
        preview->icon = asset;
        preview->cursor = cursor;
    } else if (cursor) {
        DestroyCursor(asset);
    } else {
        DestroyIcon(asset);
    }
}

static void clear_presentation(ExplorerPreview *preview)
{
    if (preview->bitmap_window && IsWindow(preview->bitmap_window))
        SendMessageW(preview->bitmap_window, STM_SETIMAGE, IMAGE_BITMAP, 0);
    if (preview->icon_window && IsWindow(preview->icon_window))
        SendMessageW(preview->icon_window, STM_SETICON, 0, 0);
    if (preview->type_window && IsWindow(preview->type_window)) SetWindowTextW(preview->type_window, L"");
    if (preview->size_window && IsWindow(preview->size_window)) SetWindowTextW(preview->size_window, L"");
    if (preview->bitmap_window && IsWindow(preview->bitmap_window)) ShowWindow(preview->bitmap_window, SW_HIDE);
    if (preview->icon_window && IsWindow(preview->icon_window)) ShowWindow(preview->icon_window, SW_HIDE);
    if (preview->presentation_bitmap) DeleteObject(preview->presentation_bitmap);
    preview->presentation_bitmap = NULL;
    preview->bitmap_window = preview->icon_window = NULL;
    preview->type_window = preview->size_window = NULL;
}

static void set_utf8_text(HWND window, const char *text)
{
    if (!window || !IsWindow(window)) return;
    WCHAR wide[128];
    if (!text || !*text || !MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, ARRAYSIZE(wide)))
        wide[0] = 0;
    SetWindowTextW(window, wide);
}

void ExplorerPreviewPresent(ExplorerPreview *preview, HWND bitmap_window, HWND icon_window,
                            HWND type_window, HWND size_window)
{
    if (!preview) return;
    clear_presentation(preview);
    preview->bitmap_window = bitmap_window;
    preview->icon_window = icon_window;
    preview->type_window = type_window;
    preview->size_window = size_window;
    set_utf8_text(type_window, preview->type);
    set_utf8_text(size_window, preview->size);

    if (preview->image && bitmap_window && IsWindow(bitmap_window))
        GdipCreateHBITMAPFromBitmap(preview->image, &preview->presentation_bitmap, 0xFFFFFFFFu);
    if (preview->presentation_bitmap) {
        SendMessageW(bitmap_window, STM_SETIMAGE, IMAGE_BITMAP, (LPARAM)preview->presentation_bitmap);
        ShowWindow(bitmap_window, SW_SHOW);
    } else if (preview->icon && icon_window && IsWindow(icon_window)) {
        SendMessageW(icon_window, STM_SETICON, (WPARAM)preview->icon, 0);
        ShowWindow(icon_window, SW_SHOW);
    }
}

void ExplorerPreviewClear(ExplorerPreview *preview)
{
    if (!preview) return;
    clear_presentation(preview);
    if (preview->image) GdipDisposeImage(preview->image);
    if (preview->icon) {
        if (preview->cursor) DestroyCursor(preview->icon);
        else DestroyIcon(preview->icon);
    }
    *preview = (ExplorerPreview){0};
}

void ExplorerPreviewLoad(ExplorerPreview *preview, const ExplorerEntry *entry, LPCWSTR path, LPCWSTR pack)
{
    ExplorerPreviewClear(preview);
    LPCWSTR extension = file_extension(path);
    if (entry->attributes & FILE_ATTRIBUTE_DIRECTORY) {
        preview->type = "Folder";
        directory_size(preview, path);
    } else {
        preview->type = preview_type(extension);
        file_size(preview, entry->bytes);
        if (!lstrcmpiW(extension, L".png")) read_png(preview, path);
        else if (!lstrcmpiW(extension, L".ico")) read_icon(preview, path, false);
        else if (!lstrcmpiW(extension, L".cur")) read_icon(preview, path, true);
    }
    /* Keep a shell icon available if converting a decoded image to HBITMAP fails. */
    if (!preview->icon) preview->icon = ExplorerFileIcon(path, entry->attributes, pack, 96);
}

bool ExplorerPreviewDraw(const ExplorerPreview *preview, HDC dc, RECT card, RECT mark)
{
    RECT target = mark;
    if (preview->width && preview->height) {
        int width = card.right - card.left, height = card.bottom - card.top;
        if (width <= 0 || height <= 0) return false;
        if ((ULONGLONG)width * preview->height > (ULONGLONG)height * preview->width)
            width = (int)((ULONGLONG)height * preview->width / preview->height);
        else
            height = (int)((ULONGLONG)width * preview->height / preview->width);
        if (width < 1) width = 1;
        if (height < 1) height = 1;
        int x = card.left + (card.right - card.left - width) / 2, y = card.top + (card.bottom - card.top - height) / 2;
        target = (RECT){x, y, x + width, y + height};
    }
    int width = target.right - target.left, height = target.bottom - target.top;
    if (preview->image) {
        GpGraphics *graphics = NULL;
        if (GdipCreateFromHDC(dc, &graphics) != 0) return false;
        bool drawn = GdipDrawImageRectI(graphics, preview->image, target.left, target.top, width, height) == 0;
        GdipDeleteGraphics(graphics);
        return drawn;
    }
    return preview->icon && DrawIconEx(dc, target.left, target.top, preview->icon, width, height, 0, NULL, DI_NORMAL);
}

void ExplorerPreviewShutdown(ExplorerPreview *preview)
{
    ExplorerPreviewClear(preview);
    if (gdiplus) GdiplusShutdown(gdiplus);
    gdiplus = 0;
}
