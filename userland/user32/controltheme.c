#include "u32.h"
#include <nova_control_theme.h>

static INIT_ONCE theme_once = INIT_ONCE_STATIC_INIT;
static NovaControlThemeApi theme_api;
static BOOL theme_available;

static BOOL CALLBACK load_theme_api(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
    (void)once; (void)parameter; (void)context;
    /* Load lazily because UXTheme uses USER32 for text and HWND policy. */
    WCHAR path[MAX_PATH];
    static const WCHAR library[] = L"\\uxtheme.dll";
    UINT length = GetSystemDirectoryW(path, ARRAYSIZE(path));
    if (!length || length > ARRAYSIZE(path) - ARRAYSIZE(library)) return TRUE;
    memcpy(path + length, library, sizeof library);
    HMODULE dll = LoadLibraryW(path);
    if (!dll) return TRUE;
    void (WINAPI *refresh)(void) = (void *)GetProcAddress(dll, "NovaThemeRefresh");
    if (refresh) refresh();
    theme_api.open = (void *)GetProcAddress(dll, "NovaOpenControlThemeData");
    if (!theme_api.open) theme_api.open = (void *)GetProcAddress(dll, "OpenThemeDataEx");
    theme_api.close = (void *)GetProcAddress(dll, "CloseThemeData");
    theme_api.background = (void *)GetProcAddress(dll, "DrawThemeBackground");
    theme_api.color = (void *)GetProcAddress(dll, "GetThemeColor");
    theme_api.size = (void *)GetProcAddress(dll, "GetThemePartSize");
    theme_api.content = (void *)GetProcAddress(dll, "GetThemeBackgroundContentRect");
    theme_api.transparent = (void *)GetProcAddress(dll, "IsThemeBackgroundPartiallyTransparent");
    theme_api.parent_background = (void *)GetProcAddress(dll, "DrawThemeParentBackgroundEx");
    theme_available = theme_api.open && theme_api.close && theme_api.background &&
                      theme_api.color && theme_api.size && theme_api.content;
    return TRUE;
}

USERAPI const NovaControlThemeApi *NovaControlTheme(void)
{
    DWORD error = GetLastError();
    InitOnceExecuteOnce(&theme_once, load_theme_api, NULL, NULL);
    SetLastError(error);
    return theme_available ? &theme_api : NULL;
}

void theme_window_destroyed(HWND hwnd)
{
    DWORD error = GetLastError();
    HMODULE dll = GetModuleHandleW(L"uxtheme.dll");
    void (WINAPI *destroy)(HWND) = dll ? (void *)GetProcAddress(dll, "NovaThemeWindowDestroyed") : NULL;
    if (destroy) destroy(hwnd);
    SetLastError(error);
}

void theme_window_changed(Wnd *wnd)
{
    DWORD error = GetLastError();
    HMODULE dll = GetModuleHandleW(L"uxtheme.dll");
    void (WINAPI *refresh)(void) = dll ? (void *)GetProcAddress(dll, "NovaThemeRefresh") : NULL;
    if (refresh) refresh();
    invalidate(wnd, NULL, TRUE, 0);
    invalidate_nc(wnd);
    SetLastError(error);
}
