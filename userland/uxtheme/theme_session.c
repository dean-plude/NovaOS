#define UXAPI __declspec(dllexport)
#include <nova_theme.h>
#include <nova_theme_palette.h>
#include "theme_session.h"
#include <string.h>

__declspec(dllimport) LONG WINAPI BCryptOpenAlgorithmProvider(void **, LPCWSTR, LPCWSTR, ULONG);
__declspec(dllimport) LONG WINAPI BCryptCloseAlgorithmProvider(void *, ULONG);
__declspec(dllimport) LONG WINAPI BCryptHash(void *, BYTE *, ULONG, BYTE *, ULONG, BYTE *, ULONG);
#define THEME_FILE_LIMIT (64u * 1024u * 1024u)
#define THEME_SETTINGS_VERSION 1u

static const WCHAR settings_key[] = L"Software\\LuceOS\\VisualStyles";
static const WCHAR settings_value[] = L"Selection";

typedef struct {
    DWORD version, enabled;
    ULONGLONG generation;
    WCHAR path[MAX_PATH];
    BYTE digest[32];
    char color[64], size[64];
} ThemeSettings;

_Static_assert(sizeof(ThemeSettings) == 696, "theme selection registry ABI");

typedef struct {
    ThemeSession view;
    void *file;
} ThemeSnapshot;

static SRWLOCK session_lock = SRWLOCK_INIT;
static ThemeSettings current_settings;
static ThemeSnapshot current;
static ULONGLONG next_check;

static void release_snapshot(ThemeSnapshot *snap)
{
    MsThemeDrawDestroy(snap->view.draw_cache);
    MsThemeClose(snap->view.model);
    if (snap->file) HeapFree(GetProcessHeap(), 0, snap->file);
    *snap = (ThemeSnapshot){0};
}

static BOOL digest_file(BYTE *bytes, DWORD size, BYTE digest[32])
{
    void *alg = NULL;
    if (BCryptOpenAlgorithmProvider(&alg, L"SHA256", NULL, 0) < 0) return FALSE;
    LONG status = BCryptHash(alg, NULL, 0, bytes, size, digest, 32);
    BCryptCloseAlgorithmProvider(alg, 0);
    return status >= 0;
}

static HRESULT load_snapshot(ThemeSettings *settings, ThemeSnapshot *snap, BOOL select)
{
    if (!settings->enabled || !settings->path[0]) return S_OK;
    HANDLE file = CreateFileW(settings->path, GENERIC_READ, FILE_SHARE_READ, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());

    LARGE_INTEGER size;
    HRESULT result = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= THEME_FILE_LIMIT) {
        DWORD length = (DWORD)size.QuadPart, read = 0;
        snap->file = HeapAlloc(GetProcessHeap(), 0, length);
        if (!snap->file) result = E_OUTOFMEMORY;
        else if (ReadFile(file, snap->file, length, &read, NULL) && read == length) {
            BYTE digest[32];
            if (digest_file(snap->file, length, digest) &&
                (select || !memcmp(settings->digest, digest, sizeof(digest)))) {
                snap->view.model = MsThemeOpen(snap->file, length,
                    settings->color[0] ? settings->color : NULL,
                    settings->size[0] ? settings->size : NULL);
                if (select && snap->view.model) memcpy(settings->digest, digest, sizeof(digest));
            }
            if (snap->view.model) {
                snap->view.draw_cache = MsThemeDrawCreate();
                result = snap->view.draw_cache ? S_OK : E_OUTOFMEMORY;
            }
        }
    }
    CloseHandle(file);
    if (FAILED(result)) release_snapshot(snap);
    return result;
}

static ThemeSettings read_settings(void)
{
    ThemeSettings value = {0};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, settings_key, settings_value, RRF_RT_REG_BINARY,
                     NULL, &value, &size) != ERROR_SUCCESS || size != sizeof(value) ||
        value.version != THEME_SETTINGS_VERSION || value.enabled > 1 ||
        value.path[MAX_PATH - 1] || value.color[sizeof(value.color) - 1] ||
        value.size[sizeof(value.size) - 1])
        return (ThemeSettings){.version = THEME_SETTINGS_VERSION};
    return value;
}

static void install_snapshot(const ThemeSettings *settings, ThemeSnapshot *snap)
{
    release_snapshot(&current);
    current_settings = *settings;
    current = *snap;
    *snap = (ThemeSnapshot){0};
    current.view.generation = settings->generation;
    current.view.path = current_settings.path;

    enum { TMT_COLOR = 204, TMT_SCROLLBAR = 1601 };
    COLORREF colors[NOVA_THEME_SYSTEM_COLOR_COUNT] = {0};
    DWORD mask = 0;
    int cls = MsThemeClass(current.view.model, (const uint16_t *)L"SysMetrics");
    if (cls >= 0) {
        for (int i = 0; i < ARRAYSIZE(colors); ++i) {
            MsProperty color;
            if (MsThemeResolve(current.view.model, cls, 0, 0, TMT_SCROLLBAR + i,
                               &color, NULL) &&
                color.type == TMT_COLOR && color.data && color.size == sizeof(COLORREF)) {
                colors[i] = MsThemeReadU32(color.data) & 0x00ffffff;
                mask |= 1u << i;
            }
        }
    }
    NovaSetThemeSystemColors(mask, colors);
}

static void refresh(BOOL force)
{
    ULONGLONG now = GetTickCount64();
    if (!force && now < next_check) return;
    next_check = now + 250;
    ThemeSettings settings = read_settings();
    if (current.view.path && !memcmp(&settings, &current_settings, sizeof(settings))) return;
    ThemeSnapshot next = {0};
    if (SUCCEEDED(load_snapshot(&settings, &next, FALSE))) install_snapshot(&settings, &next);
}

const ThemeSession *ThemeSessionAcquire(void)
{
    AcquireSRWLockExclusive(&session_lock);
    refresh(FALSE);
    return &current.view;
}

void ThemeSessionRelease(void)
{
    ReleaseSRWLockExclusive(&session_lock);
}

UXAPI void WINAPI NovaThemeRefresh(void)
{
    AcquireSRWLockExclusive(&session_lock);
    refresh(TRUE);
    ReleaseSRWLockExclusive(&session_lock);
}

UXAPI ULONGLONG WINAPI NovaThemeGeneration(void)
{
    const ThemeSession *view = ThemeSessionAcquire();
    ULONGLONG generation = view->generation;
    ThemeSessionRelease();
    return generation;
}

static BOOL CALLBACK notify_window(HWND window, LPARAM data)
{
    (void)data;
    PostMessageW(window, WM_THEMECHANGED, 0, 0);
    return TRUE;
}

static HRESULT publish(LPCWSTR path, const char *color, const char *size, BOOL enable)
{
    HANDLE writer = CreateMutexW(NULL, FALSE, L"Local\\LuceOS.VisualStyles.Selection");
    if (!writer) return HRESULT_FROM_WIN32(GetLastError());
    DWORD wait = WaitForSingleObject(writer, 5000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        DWORD error = wait == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError();
        CloseHandle(writer);
        return HRESULT_FROM_WIN32(error);
    }

    ThemeSettings value = read_settings();
    HRESULT result = S_OK;
    if (path) {
        memset(value.path, 0, sizeof(value.path));
        memset(value.digest, 0, sizeof(value.digest));
        if (*path) {
            DWORD n = GetFullPathNameW(path, MAX_PATH, value.path, NULL);
            if (!n || n >= MAX_PATH) result = E_INVALIDARG;
        }
        memset(value.color, 0, sizeof(value.color));
        memset(value.size, 0, sizeof(value.size));
        if (color) memcpy(value.color, color, strlen(color));
        if (size) memcpy(value.size, size, strlen(size));
    }
    value.enabled = enable && value.path[0];
    if (enable && !value.enabled) result = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    ++value.generation;
    if (!value.generation) ++value.generation;
    ThemeSnapshot next = {0};
    if (SUCCEEDED(result)) result = load_snapshot(&value, &next, path != NULL);
    if (SUCCEEDED(result)) {
        AcquireSRWLockExclusive(&session_lock);
        LSTATUS status = RegSetKeyValueW(HKEY_CURRENT_USER, settings_key, settings_value,
                                         REG_BINARY, &value, sizeof(value));
        result = HRESULT_FROM_WIN32(status);
        if (SUCCEEDED(result)) install_snapshot(&value, &next);
        ReleaseSRWLockExclusive(&session_lock);
    }
    release_snapshot(&next);
    ReleaseMutex(writer);
    CloseHandle(writer);
    if (SUCCEEDED(result)) EnumWindows(notify_window, 0);
    return result;
}

/* The settings frontend can choose any valid local file, or pass an empty
 * selection for classic rendering. A failed parse leaves the selection intact. */
UXAPI HRESULT WINAPI NovaApplyTheme(LPCWSTR path, const char *color, const char *size)
{
    if (!path || (color && strlen(color) >= sizeof(current_settings.color)) ||
        (size && strlen(size) >= sizeof(current_settings.size))) return E_INVALIDARG;
    return publish(path, color, size, !!*path);
}

UXAPI HRESULT WINAPI EnableTheming(BOOL enable)
{
    return publish(NULL, NULL, NULL, enable);
}
