/* Win32 bindings and state for Settings' Background page. */
#pragma once

#include "../../../include/nova_wallpaper_theme.h"
#include "../../include/nova_theme.h"

typedef struct GpImage GpImage;
typedef struct GpGraphics GpGraphics;
typedef struct GpBrush GpBrush;
typedef struct { INT X, Y; } GpPoint;
typedef struct { INT X, Y, Width, Height; } GpRect;
typedef struct {
    UINT32 version;
    void *debug_callback;
    BOOL suppress_threads, suppress_codecs;
} GdiplusStartupInput;

#define GDIP __declspec(dllimport) INT WINAPI
GDIP GdiplusStartup(ULONG_PTR *, const GdiplusStartupInput *, void *);
__declspec(dllimport) void WINAPI GdiplusShutdown(ULONG_PTR);
GDIP GdipLoadImageFromFile(const WCHAR *, GpImage **);
GDIP GdipGetImageWidth(GpImage *, UINT *);
GDIP GdipGetImageHeight(GpImage *, UINT *);
GDIP GdipGetImageThumbnail(GpImage *, UINT, UINT, GpImage **, void *, void *);
GDIP GdipDisposeImage(GpImage *);
GDIP GdipCreateFromHDC(HDC, GpGraphics **);
GDIP GdipDeleteGraphics(GpGraphics *);
GDIP GdipSetClipRectI(GpGraphics *, INT, INT, INT, INT, INT);
GDIP GdipDrawImageRectI(GpGraphics *, GpImage *, INT, INT, INT, INT);
GDIP GdipCreateSolidFill(DWORD, GpBrush **);
GDIP GdipSetSolidFillColor(GpBrush *, DWORD);
GDIP GdipCreateLineBrushFromRectI(const GpRect *, DWORD, DWORD, INT, INT, GpBrush **);
GDIP GdipFillEllipseI(GpGraphics *, GpBrush *, INT, INT, INT, INT);
GDIP GdipFillPolygonI(GpGraphics *, GpBrush *, const GpPoint *, INT, INT);
GDIP GdipFillRectangleI(GpGraphics *, GpBrush *, INT, INT, INT, INT);
GDIP GdipDeleteBrush(GpBrush *);
#undef GDIP

typedef struct {
    DWORD lStructSize;
    HWND hwndOwner;
    HINSTANCE hInstance;
    LPCWSTR lpstrFilter;
    LPWSTR lpstrCustomFilter;
    DWORD nMaxCustFilter, nFilterIndex;
    LPWSTR lpstrFile;
    DWORD nMaxFile;
    LPWSTR lpstrFileTitle;
    DWORD nMaxFileTitle;
    LPCWSTR lpstrInitialDir, lpstrTitle;
    DWORD Flags;
    WORD nFileOffset, nFileExtension;
    LPCWSTR lpstrDefExt;
    LPARAM lCustData;
    UINT_PTR (CALLBACK *lpfnHook)(HWND, UINT, WPARAM, LPARAM);
    LPCWSTR lpTemplateName;
    void *pvReserved;
    DWORD dwReserved, FlagsEx;
} OPENFILENAMEW;

__declspec(dllimport) BOOL WINAPI GetOpenFileNameW(OPENFILENAMEW *);

enum {
    OFN_NOCHANGEDIR = 0x0008,
    OFN_PATHMUSTEXIST = 0x0800,
    OFN_FILEMUSTEXIST = 0x1000,
    OFN_EXPLORER = 0x80000,
    DESKTOP_WALLPAPER_CHANGED = 0x0014,
    GDIP_CLIP_REPLACE = 0,
    GDIP_LINEAR_VERTICAL = 1,
    GDIP_WRAP_TILE = 0,
    GDIP_FILL_ALTERNATE = 0,
};

#define SETTINGS_WALLPAPER_DIR L"C:\\Windows\\Web\\Wallpaper\\"
static const WCHAR personalization_key[] = L"Software\\NovaOS\\Personalization";
static const WCHAR desktop_key[] = L"Control Panel\\Desktop";
static const WCHAR default_wallpaper[] = SETTINGS_WALLPAPER_DIR L"Aurora-Sunrise.png";

typedef struct {
    WCHAR path[MAX_PATH];
    char label[72];
    GpImage *thumbnail;
    bool attempted;
} BackgroundPicture;

static BackgroundPicture pictures[NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES];
static unsigned picture_count;
static unsigned selected_theme;
static WCHAR selected_picture[MAX_PATH];
static WCHAR last_visual_style[MAX_PATH];
static char visual_style_label[MAX_PATH];
static bool visual_style_enabled;
static ULONG_PTR gdiplus;
static LPCWSTR picture_basename(LPCWSTR path);

static void visual_style_name(LPCWSTR path, char *out, size_t out_size)
{
    char full[MAX_PATH * 4];
    if (!WideCharToMultiByte(CP_UTF8, 0, path, -1, full, sizeof(full), NULL, NULL)) {
        snprintf(out, out_size, "Installed visual style");
        return;
    }
    char *file = strrchr(full, '\\');
    if (!file) file = strrchr(full, '/');
    char *folder = NULL;
    if (file) {
        *file++ = 0;
        char *separator = strrchr(full, '\\');
        if (!separator) separator = strrchr(full, '/');
        folder = separator ? separator + 1 : full;
    }
    if (folder && *folder)
        snprintf(out, out_size, "%.96s\\%.96s", folder, file);
    else
        snprintf(out, out_size, "%.192s", file ? file : full);
}

static void load_visual_style_selection(void)
{
    WCHAR path[MAX_PATH] = {0};
    visual_style_label[0] = 0;
    visual_style_enabled = FALSE;
    if (SUCCEEDED(GetCurrentThemeName(path, MAX_PATH, NULL, 0, NULL, 0)) && path[0]) {
        visual_style_enabled = TRUE;
        lstrcpynW(last_visual_style, path, MAX_PATH);
        RegSetKeyValueW(HKEY_CURRENT_USER, personalization_key, L"VisualStyle",
                        REG_SZ, last_visual_style,
                        (lstrlenW(last_visual_style) + 1) * sizeof(WCHAR));
    } else {
        DWORD bytes = sizeof(last_visual_style);
        if (RegGetValueW(HKEY_CURRENT_USER, personalization_key, L"VisualStyle", RRF_RT_REG_SZ,
                         NULL, last_visual_style, &bytes) != ERROR_SUCCESS)
            last_visual_style[0] = 0;
        last_visual_style[MAX_PATH - 1] = 0;
    }
    if (!visual_style_enabled) lstrcpynW(path, last_visual_style, MAX_PATH);
    if (!path[0]) {
        strcpy(visual_style_label, "Classic");
        return;
    }

    char name[196];
    visual_style_name(path, name, sizeof(name));
    if (visual_style_enabled) snprintf(visual_style_label, sizeof(visual_style_label), "%s", name);
    else snprintf(visual_style_label, sizeof(visual_style_label), "Classic (last used: %s)", name);
}

static void release_pictures(void)
{
    for (unsigned i = 0; i < picture_count; ++i)
        if (pictures[i].thumbnail) GdipDisposeImage(pictures[i].thumbnail);
    picture_count = 0;
}

static LPCWSTR picture_basename(LPCWSTR path)
{
    LPCWSTR name = path;
    for (; *path; ++path)
        if (*path == L'\\' || *path == L'/') name = path + 1;
    return name;
}

static bool add_background_picture(LPCWSTR path)
{
    if (picture_count >= NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES ||
        lstrlenW(path) >= MAX_PATH) return false;

    BackgroundPicture *picture = &pictures[picture_count++];
    *picture = (BackgroundPicture){0};
    lstrcpyW(picture->path, path);
    WCHAR name[MAX_PATH];
    lstrcpyW(name, picture_basename(path));
    int length = lstrlenW(name);
    if (length >= 4 && !lstrcmpiW(name + length - 4, L".png")) name[length - 4] = 0;
    for (int units = lstrlenW(name); units > 0; --units) {
        int count = WideCharToMultiByte(CP_UTF8, 0, name, units, picture->label,
                                        sizeof(picture->label) - 1, NULL, NULL);
        if (count) { picture->label[count] = 0; break; }
    }
    return true;
}

static bool wallpaper_path(WCHAR path[MAX_PATH], LPCWSTR filename)
{
    if (lstrlenW(SETTINGS_WALLPAPER_DIR) + lstrlenW(filename) >= MAX_PATH) return false;
    lstrcpyW(path, SETTINGS_WALLPAPER_DIR);
    lstrcatW(path, filename);
    return true;
}

static void load_personalization(void)
{
    release_pictures();
    load_visual_style_selection();
    if (!gdiplus) {
        const GdiplusStartupInput input = {.version = 1};
        if (GdiplusStartup(&gdiplus, &input, NULL) != 0) gdiplus = 0;
    }

    selected_theme = NOVA_WM_WALLPAPER_AURORA;
    WCHAR name[32];
    DWORD size = sizeof(name);
    if (RegGetValueW(HKEY_CURRENT_USER, personalization_key, L"Theme",
                     RRF_RT_REG_SZ, NULL, name, &size) == ERROR_SUCCESS) {
        name[31] = 0;
        for (unsigned i = 0; i < NOVA_WM_WALLPAPER_THEME_COUNT; ++i) {
            WCHAR candidate[32];
            MultiByteToWideChar(CP_UTF8, 0, nova_wallpaper_themes[i].name, -1, candidate, 32);
            if (!lstrcmpiW(candidate, name)) { selected_theme = i; break; }
        }
    }

    size = sizeof(selected_picture);
    if (RegGetValueW(HKEY_CURRENT_USER, desktop_key, L"Wallpaper", RRF_RT_REG_SZ,
                     NULL, selected_picture, &size) != ERROR_SUCCESS || !selected_picture[0])
        lstrcpyW(selected_picture, default_wallpaper);
    selected_picture[MAX_PATH - 1] = 0;
    WIN32_FIND_DATAW found;
    HANDLE files = FindFirstFileW(SETTINGS_WALLPAPER_DIR L"*.png", &found);
    bool selected_installed = false;
    if (files != INVALID_HANDLE_VALUE) {
        do {
            WCHAR path[MAX_PATH];
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
                !wallpaper_path(path, found.cFileName)) continue;
            if (!lstrcmpiW(path, selected_picture)) selected_installed = true;
            if (!add_background_picture(path)) break;
        } while (FindNextFileW(files, &found));
        FindClose(files);
    }
    if (!selected_installed && GetFileAttributesW(selected_picture) != INVALID_FILE_ATTRIBUTES)
        add_background_picture(selected_picture);
}

static void release_personalization(void)
{
    release_pictures();
    if (gdiplus) GdiplusShutdown(gdiplus);
}

static LSTATUS write_wallpaper(LPCWSTR path)
{
    return RegSetKeyValueW(HKEY_CURRENT_USER, desktop_key, L"Wallpaper", REG_SZ, path,
                          (lstrlenW(path) + 1) * sizeof(WCHAR));
}

static bool apply_personalization(HWND window, unsigned theme, LPCWSTR path)
{
    WCHAR previous[MAX_PATH] = {0};
    DWORD size = sizeof(previous);
    bool had_wallpaper = false;
    if (path) {
        LSTATUS old = RegGetValueW(HKEY_CURRENT_USER, desktop_key, L"Wallpaper",
                                   RRF_RT_REG_SZ, NULL, previous, &size);
        if (old != ERROR_SUCCESS && old != ERROR_FILE_NOT_FOUND && old != ERROR_PATH_NOT_FOUND)
            return false;
        had_wallpaper = old == ERROR_SUCCESS;
        previous[MAX_PATH - 1] = 0;
        if (write_wallpaper(path) != ERROR_SUCCESS) return false;
    }
    WCHAR name[32];
    MultiByteToWideChar(CP_UTF8, 0, nova_wallpaper_themes[theme].name, -1, name, 32);
    if (RegSetKeyValueW(HKEY_CURRENT_USER, personalization_key, L"Theme", REG_SZ,
                        name, (lstrlenW(name) + 1) * sizeof(WCHAR)) != ERROR_SUCCESS) {
        if (path && had_wallpaper) write_wallpaper(previous);
        else if (path) RegDeleteKeyValueW(HKEY_CURRENT_USER, desktop_key, L"Wallpaper");
        return false;
    }

    selected_theme = theme;
    if (path) lstrcpyW(selected_picture, path);
    HWND shell = GetShellWindow();
    if (shell) SendMessageTimeoutW(shell, WM_SETTINGCHANGE, path ? DESKTOP_WALLPAPER_CHANGED : 0,
                                    (LPARAM)(path ? desktop_key : personalization_key),
                                    SMTO_ABORTIFHUNG, 750, NULL);
    InvalidateRect(window, NULL, FALSE);
    return true;
}

static void add_picture(HWND window)
{
    WCHAR source[MAX_PATH] = {0};
    OPENFILENAMEW dialog = {
        .lStructSize = sizeof(dialog), .hwndOwner = window,
        .lpstrFilter = L"PNG pictures (*.png)\0*.png\0", .nFilterIndex = 1,
        .lpstrFile = source, .nMaxFile = MAX_PATH, .lpstrInitialDir = L"C:\\Pictures",
        .lpstrTitle = L"Add a picture", .lpstrDefExt = L"png",
        .Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST,
    };
    if (!GetOpenFileNameW(&dialog)) return;

    GpImage *picture = NULL;
    int length = lstrlenW(source);
    if (length < 4 || lstrcmpiW(source + length - 4, L".png") ||
        !gdiplus || GdipLoadImageFromFile(source, &picture) != 0 || !picture) {
        MessageBoxW(window, L"This picture could not be opened.", L"Add a picture", MB_OK | MB_ICONWARNING);
        return;
    }
    GdipDisposeImage(picture);
    WCHAR installed[MAX_PATH];
    bool copied = wallpaper_path(installed, picture_basename(source)) &&
                  lstrcmpiW(source, installed) && CopyFileW(source, installed, TRUE);
    LPCWSTR path = copied ? installed : source;
    if ((path[0] != L'C' && path[0] != L'c') || path[1] != L':' || path[2] != L'\\' ||
        !apply_personalization(window, NOVA_WM_WALLPAPER_AURORA, path)) {
        if (copied) DeleteFileW(installed);
        MessageBoxW(window, L"This picture could not be set as the desktop background.",
                    L"Add a picture", MB_OK | MB_ICONWARNING);
        return;
    }
    load_personalization();
}

static void choose_visual_style(HWND window)
{
    WCHAR source[MAX_PATH] = {0};
    OPENFILENAMEW dialog = {
        .lStructSize = sizeof(dialog), .hwndOwner = window,
        .lpstrFilter = L"Windows visual styles (*.msstyles)\0*.msstyles\0All files (*.*)\0*.*\0\0",
        .nFilterIndex = 1, .lpstrFile = source, .nMaxFile = MAX_PATH,
        .lpstrInitialDir = L"C:\\Windows\\Resources\\Themes",
        .lpstrTitle = L"Choose a Windows visual style", .lpstrDefExt = L"msstyles",
        .Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST,
    };
    if (!GetOpenFileNameW(&dialog)) return;
    HRESULT result = NovaApplyTheme(source, NULL, NULL);
    if (FAILED(result)) {
        MessageBoxW(window, L"This visual style could not be loaded. The current selection is unchanged.",
                    L"Personalization", MB_OK | MB_ICONWARNING);
        return;
    }
    load_visual_style_selection();
    InvalidateRect(window, NULL, FALSE);
}

static void toggle_visual_style(HWND window)
{
    HRESULT result = EnableTheming(!visual_style_enabled);
    if (FAILED(result)) {
        MessageBoxW(window, visual_style_enabled ?
                    L"The classic visual style could not be selected." :
                    L"The previous visual style could not be enabled. Choose a .msstyles file first.",
                    L"Personalization", MB_OK | MB_ICONWARNING);
        return;
    }
    load_visual_style_selection();
    InvalidateRect(window, NULL, FALSE);
}

static DWORD preview_argb(uint32_t color, unsigned opacity)
{
    return (opacity << 24) | (GetRValue(color) << 16) | (GetGValue(color) << 8) | GetBValue(color);
}

typedef struct { GpGraphics *graphics; GpBrush *solid; } BackgroundPreview;

static void preview_gradient(void *ctx, NovaWallpaperRect r, uint32_t top, uint32_t bottom)
{
    BackgroundPreview *draw = ctx;
    RECT native = bounds(NATIVE_RECT(r.x, r.y, r.w, r.h));
    GpRect rect = {native.left, native.top, native.right - native.left, native.bottom - native.top};
    GpBrush *gradient = NULL;
    if (!GdipCreateLineBrushFromRectI(&rect, preview_argb(top, 255), preview_argb(bottom, 255),
                                     GDIP_LINEAR_VERTICAL, GDIP_WRAP_TILE, &gradient)) {
        GdipFillRectangleI(draw->graphics, gradient, rect.X, rect.Y, rect.Width, rect.Height);
        GdipDeleteBrush(gradient);
    }
}

static void preview_fill(void *ctx, NovaWallpaperRect r, uint32_t color, unsigned opacity)
{
    BackgroundPreview *draw = ctx;
    RECT native = bounds(NATIVE_RECT(r.x, r.y, r.w, r.h));
    GdipSetSolidFillColor(draw->solid, preview_argb(color, opacity));
    GdipFillRectangleI(draw->graphics, draw->solid, native.left, native.top,
                       native.right - native.left, native.bottom - native.top);
}

static void preview_circle(void *ctx, int x, int y, int radius, uint32_t color)
{
    BackgroundPreview *draw = ctx;
    GdipSetSolidFillColor(draw->solid, preview_argb(color, 255));
    GdipFillEllipseI(draw->graphics, draw->solid, px(x - radius), px(y - radius),
                      px(radius * 2), px(radius * 2));
}

static bool preview_clip(BackgroundPreview *draw, GdiRect box)
{
    RECT area = bounds(box), clip = bounds(active_clip);
    if (!draw->graphics || !IntersectRect(&area, &area, &clip) ||
        !IntersectRect(&area, &area, &update)) return false;
    return !GdipSetClipRectI(draw->graphics, area.left, area.top, area.right - area.left,
                             area.bottom - area.top, GDIP_CLIP_REPLACE);
}

static void preview_image(BackgroundPreview *draw, GdiRect box, GpImage *image)
{
    RECT r = bounds(box);
    UINT iw, ih;
    if (GdipGetImageWidth(image, &iw) || GdipGetImageHeight(image, &ih) || !iw || !ih) return;
    int width = r.right - r.left, height = r.bottom - r.top;
    int dw = width, dh = height;
    if ((uint64_t)iw * height > (uint64_t)ih * width) dw = (int)((uint64_t)iw * height / ih);
    else dh = (int)((uint64_t)ih * width / iw);
    GdipDrawImageRectI(draw->graphics, image, r.left - (dw - width) / 2,
                        r.top - (dh - height) / 2, dw, dh);
}

static GpImage *picture_thumbnail(BackgroundPicture *picture)
{
    if (picture->attempted) return picture->thumbnail;
    picture->attempted = true;
    GpImage *source = NULL;
    if (!GdipLoadImageFromFile(picture->path, &source) && source) {
        UINT iw, ih;
        if (!GdipGetImageWidth(source, &iw) && !GdipGetImageHeight(source, &ih) && iw && ih) {
            UINT w = NOVA_WM_WALLPAPER_THUMB_WIDTH, h = NOVA_WM_WALLPAPER_THUMB_HEIGHT;
            if ((uint64_t)iw * h > (uint64_t)ih * w) h = (UINT)((uint64_t)ih * w / iw);
            else w = (UINT)((uint64_t)iw * h / ih);
            GdipGetImageThumbnail(source, w ? w : 1, h ? h : 1, &picture->thumbnail, NULL, NULL);
        }
        GdipDisposeImage(source);
    }
    return picture->thumbnail;
}

static void preview_theme(BackgroundPreview *draw, GdiRect box, unsigned theme)
{
    if (!preview_clip(draw, box)) return;
    NovaWallpaperRect r = {box.x, box.y, box.w, box.h};
    if (theme == NOVA_WM_WALLPAPER_AURORA) {
        GpImage *image = NULL;
        for (unsigned i = 0; i < picture_count; ++i)
            if (!lstrcmpiW(selected_picture, pictures[i].path)) {
                image = picture_thumbnail(&pictures[i]);
                break;
            }
        if (image) preview_image(draw, box, image);
        else {
            const NovaWallpaperDrawing recipe = {draw, preview_gradient, preview_fill, preview_circle};
            NovaWallpaperDrawAurora(r, &recipe);
        }
        preview_fill(draw, r, NOVA_WALLPAPER_AURORA_SHADE, NOVA_WALLPAPER_AURORA_SHADE_OPACITY);
        return;
    }

    const NovaWallpaperTheme *palette = &nova_wallpaper_themes[theme];
    preview_gradient(draw, r, palette->sky_top, palette->sky_mid);
    NovaWallpaperWaveBounds wave = {r.w, r.h, r.y};
    for (unsigned layer = 0; layer < sizeof(palette->wave) / sizeof(palette->wave[0]); ++layer) {
        GpPoint points[19];
        for (unsigned i = 0; i <= 16; ++i) {
            int x = r.w * (int)i / 16;
            points[i] = (GpPoint){px(r.x + x), px(NovaWallpaperWaveTop(wave, layer, (r.x + x) * 256) / 256)};
        }
        points[17] = (GpPoint){px(r.x + r.w), px(r.y + r.h)};
        points[18] = (GpPoint){px(r.x), px(r.y + r.h)};
        GdipSetSolidFillColor(draw->solid, preview_argb(palette->wave[layer], 255));
        GdipFillPolygonI(draw->graphics, draw->solid, points, 19, GDIP_FILL_ALTERNATE);
    }
}

static void background_card(GdiRect card, bool selected)
{
    GdiRoundRect(card, 8, UI_CARD, GDI_TRANSPARENT);
    if (selected) GdiRoundBorderAlpha(card, 8, UI_ACCENT, 255);
}

static void paint_personalization(SettingsBackgroundLayout a)
{
    GdiTextBold(a.x, a.visual_style_y, "Windows visual style", UI_TEXT);
    GdiTextT(a.x, a.visual_style_y + 30, visual_style_label, UI_TEXT2);
    GdiRect browse = SettingsVisualStyleBrowseButton(&a);
    GdiRoundRect(browse, 6, UI_ACCENT, GDI_TRANSPARENT);
    GdiTextCenter(browse.x, browse.y + 7, browse.w, "Browse...", UI_BG);
    GdiRect toggle = SettingsVisualStyleToggleButton(&a);
    GdiRoundRect(toggle, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(toggle, 6, UI_LINE, 255);
    GdiTextCenter(toggle.x, toggle.y + 7, toggle.w,
                  visual_style_enabled ? "Classic" : "Enable", UI_TEXT);

    GdiTextBold(a.x, a.theme_y, "Theme", UI_TEXT);

    BackgroundPreview preview = {0};
    if (gdiplus && !GdipCreateFromHDC(dc, &preview.graphics) &&
        GdipCreateSolidFill(0, &preview.solid) != 0) {
        GdipDeleteGraphics(preview.graphics);
        preview.graphics = NULL;
    }
    for (unsigned i = 0; i < NOVA_WM_WALLPAPER_THEME_COUNT; ++i) {
        GdiRect r = SettingsBackgroundThemeRect(&a, i);
        if (!GdiInClip(r)) continue;
        background_card(r, i == selected_theme);
        preview_theme(&preview, NATIVE_RECT(r.x + 6, r.y + 6, r.w - 12, SETTINGS_THEME_CARD_H - 12), i);
        GdiTextT(r.x + 10, r.y + SETTINGS_THEME_CARD_H + 2, nova_wallpaper_themes[i].name, UI_TEXT);
    }

    GdiTextBold(a.x, a.picture_y - 26, "Picture", UI_TEXT);
    if (a.w > 430)
        GdiTextT(a.x + 80, a.picture_y - 26,
                 "The Aurora theme with your picture  -  C:\\Windows\\Web\\Wallpaper", UI_TEXT2);
    if (!picture_count) GdiTextT(a.x, a.picture_y, "No pictures in C:\\Windows\\Web\\Wallpaper.", UI_TEXT2);
    for (unsigned i = 0; i < picture_count; ++i) {
        GdiRect r = SettingsBackgroundPictureRect(&a, i);
        if (!GdiInClip(r)) continue;
        bool selected = selected_theme == NOVA_WM_WALLPAPER_AURORA && !lstrcmpiW(pictures[i].path, selected_picture);
        background_card(r, selected);
        GdiRect image = NATIVE_RECT(r.x + 5, r.y + 5, r.w - 10, r.h - 36);
        GpImage *thumbnail = preview_clip(&preview, image) ? picture_thumbnail(&pictures[i]) : NULL;
        if (thumbnail) preview_image(&preview, image, thumbnail);
        else GdiRoundRect(image, 4, UI_HOVER, GDI_TRANSPARENT);
        GdiTextT(r.x + 10, r.y + r.h - 26, pictures[i].label, selected ? UI_ACCENT : UI_TEXT);
    }
    if (preview.solid) GdipDeleteBrush(preview.solid);
    if (preview.graphics) GdipDeleteGraphics(preview.graphics);

    GdiTextBold(a.x, a.add_y, "Add a picture", UI_TEXT);
    int row_y = a.add_y + 26;
    GdiRoundRect(NATIVE_RECT(a.x, row_y, a.w, SETTINGS_BACKGROUND_ADD_ROW_H - 6), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(a.x + 16, row_y + 11, "PNG picture", UI_TEXT);
    GdiRect button = SettingsBackgroundAddButton(a.x, row_y, a.w);
    GdiRoundRect(button, 6, UI_ACCENT, GDI_TRANSPARENT);
    GdiTextCenter(button.x, button.y + 7, button.w, "Add", UI_BG);
}
