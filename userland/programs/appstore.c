/* App Store owns the catalog view and delegates its network refresh to winget. */
#include <windows.h>
#include <shellapi.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "native_window_paint.h"
#include "explorer/icon_set.h"
#include "store_catalog_win32.h"
#include "store_command.h"
#include "../../include/nova_update_device.h"
#define STORE_RECT NATIVE_RECT
#include "../../kernel/apps/store_view.h"

static StoreCatalog *catalog;
static StoreBadges *badges;
static HFONT bold, heading;
static HICON store_icon;
static WCHAR icon_set[MAX_PATH] = L"Beam";
static int icon_size;
static unsigned category, visible_count;
static int scroll;
static unsigned visible[STORE_MAX_APPS];
static char message[96];
static HANDLE refresh_process;
static HANDLE install_process;
static HANDLE download_process, download_cancel;
static HANDLE stage_process;
static NovaUpdateStatus system_update;
static bool update_known, update_request_failed;
static unsigned displayed_update_button, update_pressed;
static unsigned installing;
static unsigned downloading;
static WCHAR pending_install[STORE_INSTALL_NAME_CAP];
static struct {
    char text[96];
    bool failed;
} row_result[STORE_MAX_APPS];
#define REFRESH_TIMER 1
#define INSTALL_TIMER 2
#define DOWNLOAD_TIMER 3
#define UPDATE_TIMER 4
#define ICON_SET_TIMER 5
#define INSTALL_REQUEST (WM_APP + 2)

__declspec(dllimport) LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR command, int *count);

#ifdef _WIN64
#define NATIVE_SYSTEM L"C:\\Windows\\System32\\"
#else
#define NATIVE_SYSTEM L"C:\\Windows\\Sysnative\\"
#endif

BOOL WINAPI GradientFill(HDC, void *, ULONG, void *, ULONG, ULONG);

static GdiColor GdiLerp(GdiColor a, GdiColor b, int blend)
{
    return RGB((GetRValue(a) * (255 - blend) + GetRValue(b) * blend) / 255,
               (GetGValue(a) * (255 - blend) + GetGValue(b) * blend) / 255,
               (GetBValue(a) * (255 - blend) + GetBValue(b) * blend) / 255);
}

static void GdiRoundGradV(GdiRect r, int radius, GdiColor top, GdiColor bottom)
{
    /* The stock tiles use an opaque vertical gradient. The HDC supplies clipping. */
    (void)radius;
    RECT rect = bounds(r);
    struct {
        LONG x, y;
        USHORT red, green, blue, alpha;
    } vertices[] = {
        {rect.left, rect.top, GetRValue(top) << 8, GetGValue(top) << 8, GetBValue(top) << 8, 0},
        {rect.right, rect.bottom, GetRValue(bottom) << 8, GetGValue(bottom) << 8, GetBValue(bottom) << 8, 0},
    };
    struct {
        ULONG first, second;
    } mesh = {0, 1};
    if (!GradientFill(dc, vertices, 2, &mesh, 1, 1))
        GdiFillRect(r, bottom);
}

static void style_text(HFONT style, int x, int y, const char *text, GdiColor color)
{
    HGDIOBJ old = SelectObject(dc, style);
    GdiTextT(x, y, text, color);
    SelectObject(dc, old);
}

static void GdiTextBold(int x, int y, const char *text, GdiColor color)
{
    style_text(bold, x, y, text, color);
}

static void GdiTextLarge(int x, int y, const char *text, GdiColor color)
{
    style_text(heading, x, y, text, color);
}

static int GdiTextBoldW(const char *text)
{
    HGDIOBJ old = SelectObject(dc, bold);
    int width = GdiTextW(text);
    SelectObject(dc, old);
    return width;
}

static void UiPaintButton(GdiRect r, const char *label, bool primary)
{
    GdiRoundRect(r, 6, primary ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
    if (!primary)
        GdiRoundBorderAlpha(r, 6, GDI_WHITE, 18);
    GdiTextCenter(r.x, r.y + (r.h - GDI_FONT_H) / 2, r.w, label, primary ? RGB(0, 0, 0) : UI_TEXT);
}

static void UiPaintScrollbar(const NovaWmScrollPaint *bar, GdiRect c)
{
    if (bar->max <= bar->page || bar->height <= 4)
        return;
    GdiRect rect = STORE_RECT(c.x + bar->x, c.y + bar->y, bar->width, bar->height);
    GdiFillRect(rect, UI_PANEL);
    int track = rect.h - 4, thumb = MulDiv(track, bar->page, bar->max);
    if (thumb < 8)
        thumb = track < 8 ? track : 8;
    int y = rect.y + 2 + MulDiv(track - thumb, bar->pos, bar->max - bar->page);
    GdiRoundRect(STORE_RECT(rect.x + 3, y, rect.w - 6, thumb), 3, UI_HOVER, GDI_TRANSPARENT);
}

#include "../../kernel/apps/store_chrome.inc"

static char *read_file(const char *path, DWORD limit, DWORD *bytes)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    LARGE_INTEGER size;
    char *text = NULL;
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart <= limit) {
        text = malloc((size_t)size.QuadPart);
        if (text &&
            (!ReadFile(f, text, (DWORD)size.QuadPart, bytes, NULL) || *bytes != (DWORD)size.QuadPart)) {
            free(text);
            text = NULL;
        }
    }
    CloseHandle(f);
    return text;
}

static void load_catalog(void)
{
    static const char *const paths[] = {"C:" STORE_CATALOG_PATH, "C:" STORE_DEFAULT_PATH};
    DWORD bytes;
    for (unsigned i = 0; i < sizeof(paths) / sizeof(*paths); ++i) {
        char *data = read_file(paths[i], STORE_JSON_MAX, &bytes);
        if (!data)
            continue;
        StoreCatalog *parsed = store_catalog_parse(data, bytes);
        free(data);
        if (!parsed)
            continue;
        free(catalog);
        catalog = parsed;
        strcpy(message, i ? "Using offline catalog" : "Using saved catalog");
        break;
    }
    if (!catalog)
        strcpy(message, "No valid local catalog");
    char *data = read_file("C:" STORE_BADGES_PATH, STORE_BADGES_MAX, &bytes);
    if (data) {
        StoreBadges *parsed = store_badges_parse(data, bytes);
        free(data);
        if (parsed) {
            free(badges);
            badges = parsed;
        }
    }
}

static void rebuild_rows(void)
{
    visible_count = 0;
    if (!catalog)
        return;
    for (int i = 0; i < catalog->count; ++i) {
        const StoreApp *app = &catalog->apps[i];
        char path[MAX_PATH];
        if (category == CAT_ALL || category == (unsigned)app->category ||
            (category == CAT_INSTALLED &&
             (store_installed(app, path) || (app->kind == KIND_PORTABLE && store_downloaded(app, path)))))
            visible[visible_count++] = (unsigned)i;
    }
}

static void refresh_catalog(HWND w)
{
    if (refresh_process) return;
    if (install_process || download_process) {
        strcpy(message, "Finish the app operation first");
        InvalidateRect(w, NULL, FALSE);
        return;
    }
    STARTUPINFOW startup = { .cb = sizeof(startup) };
    PROCESS_INFORMATION process;
    WCHAR args[] = L"winget.exe --refresh-store-catalog";
    if (!SetTimer(w, REFRESH_TIMER, 100, NULL)) {
        strcpy(message, "Could not start catalog refresh");
    } else if (CreateProcessW(NATIVE_SYSTEM L"winget.exe", args, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                              NULL, NULL, &startup, &process)) {
        CloseHandle(process.hThread);
        refresh_process = process.hProcess;
        strcpy(message, "Refreshing catalog...");
    } else {
        KillTimer(w, REFRESH_TIMER);
        strcpy(message, "Could not start catalog refresh");
    }
    InvalidateRect(w, NULL, FALSE);
}

static void poll_refresh(HWND w)
{
    if (!refresh_process || WaitForSingleObject(refresh_process, 0) == WAIT_TIMEOUT) return;
    DWORD result = STORE_REFRESH_FAILED;
    GetExitCodeProcess(refresh_process, &result);
    CloseHandle(refresh_process);
    refresh_process = NULL;
    KillTimer(w, REFRESH_TIMER);
    const char *status = "Refresh failed; keeping catalog";
    switch (result) {
    case STORE_REFRESH_OK:
    case STORE_REFRESH_BADGES_KEPT:
        load_catalog();
        rebuild_rows();
        memset(row_result, 0, sizeof(row_result));
        scroll = 0;
        status = result == STORE_REFRESH_OK ? "Catalog and badges updated" : "Catalog updated; badges kept";
        break;
    case STORE_REFRESH_BAD_URL:
        status = "Catalog URL must use HTTPS";
        break;
    case STORE_REFRESH_BAD_JSON:
        status = "Invalid JSON; keeping catalog";
        break;
    case STORE_REFRESH_WRITE_FAILED:
        status = "Could not save; keeping catalog";
        break;
    }
    strcpy(message, status);
    char trace[160];
    snprintf(trace, sizeof(trace), "[STORE] Catalog: %s\n", status);
    OutputDebugStringA(trace);
    if ((result == STORE_REFRESH_OK || result == STORE_REFRESH_BADGES_KEPT) && catalog) {
        snprintf(trace, sizeof(trace), "[STORE] Catalog: now %d apps\n", catalog->count);
        OutputDebugStringA(trace);
    }
    InvalidateRect(w, NULL, FALSE);
}

static unsigned row_button(unsigned index, char path[MAX_PATH])
{
    const StoreApp *app = &catalog->apps[index];
    if (download_process && downloading == index) return BTN_CANCEL;
    if (install_process && installing == index && app->kind == KIND_ARCHIVE) return BTN_NONE;
    if (app->exe && store_installed(app, path))
        return app->category == CAT_RUNTIMES ? BTN_NONE : BTN_OPEN;
    if (store_downloaded(app, path)) return app->kind == KIND_PORTABLE ? BTN_RUN : BTN_INSTALL;
    return BTN_GET;
}

static void set_row_result(unsigned index, const char *text, bool failed)
{
    snprintf(row_result[index].text, sizeof(row_result[index].text), "%s", text);
    row_result[index].failed = failed;
}

static void report_result(unsigned index, const char *result)
{
    char line[256];
    snprintf(line, sizeof(line), "[STORE] %s: %s\n", catalog->apps[index].name, result);
    OutputDebugStringA(line);
}

static HANDLE spawn_download_helper(unsigned index, const WCHAR *filename, HANDLE cancel)
{
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &bytes);
    LPPROC_THREAD_ATTRIBUTE_LIST attributes = HeapAlloc(GetProcessHeap(), 0, bytes);
    if (!attributes) return NULL;
    HANDLE child = NULL;
    if (InitializeProcThreadAttributeList(attributes, 1, 0, &bytes)) {
        WCHAR command[MAX_PATH + 64];
        int count = swprintf(command, ARRAYSIZE(command), L"winget.exe --download-store %u \"%ls\" %llu",
                             index, filename, (unsigned long long)(ULONG_PTR)cancel);
        STARTUPINFOEXW startup = {0};
        startup.StartupInfo.cb = sizeof(startup);
        startup.lpAttributeList = attributes;
        PROCESS_INFORMATION process;
        if (count > 0 && (size_t)count < ARRAYSIZE(command) &&
            UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                      &cancel, sizeof(cancel), NULL, NULL) &&
            CreateProcessW(NATIVE_SYSTEM L"winget.exe", command, NULL, NULL, TRUE,
                           CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, NULL, NULL,
                           &startup.StartupInfo, &process)) {
            CloseHandle(process.hThread);
            child = process.hProcess;
        }
        DeleteProcThreadAttributeList(attributes);
    }
    HeapFree(GetProcessHeap(), 0, attributes);
    return child;
}

static void start_download(HWND w, unsigned index)
{
    if (download_process) {
        set_row_result(index, "Another download is in progress", true);
        return;
    }
    WCHAR name[MAX_PATH];
    if (!MultiByteToWideChar(CP_UTF8, 0, catalog->apps[index].file, -1, name, ARRAYSIZE(name)) ||
        !SetTimer(w, DOWNLOAD_TIMER, 100, NULL)) {
        set_row_result(index, "Could not start the download", true);
        return;
    }
    SECURITY_ATTRIBUTES security = { .nLength = sizeof(security), .bInheritHandle = TRUE };
    HANDLE cancel = CreateEventW(&security, TRUE, FALSE, NULL);
    HANDLE child = cancel ? spawn_download_helper(index, name, cancel) : NULL;
    if (!child) {
        if (cancel) CloseHandle(cancel);
        KillTimer(w, DOWNLOAD_TIMER);
        set_row_result(index, "Could not start the download", true);
        return;
    }
    download_cancel = cancel;
    download_process = child;
    downloading = index;
    set_row_result(index, "Downloading...", false);
}

static void poll_download(HWND w)
{
    if (!download_process || WaitForSingleObject(download_process, 0) == WAIT_TIMEOUT) return;
    DWORD result = STORE_DOWNLOAD_FAILED;
    GetExitCodeProcess(download_process, &result);
    CloseHandle(download_process);
    CloseHandle(download_cancel);
    download_process = download_cancel = NULL;
    KillTimer(w, DOWNLOAD_TIMER);
    switch (result) {
    case STORE_DOWNLOAD_OK: {
        set_row_result(downloading, "Downloaded to C:\\Downloads", false);
        char path[MAX_PATH], result_text[64] = "Downloaded";
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (store_downloaded(&catalog->apps[downloading], path) &&
            GetFileAttributesExA(path, GetFileExInfoStandard, &data)) {
            ULONGLONG bytes = ((ULONGLONG)data.nFileSizeHigh << 32) | data.nFileSizeLow;
            snprintf(result_text, sizeof(result_text), "Downloaded %.1f MB", (double)bytes / (1024 * 1024));
        }
        report_result(downloading, result_text);
        rebuild_rows();
        break;
    }
    case STORE_DOWNLOAD_CANCELLED:
        set_row_result(downloading, "", false);
        report_result(downloading, "Download cancelled");
        break;
    case STORE_DOWNLOAD_TOO_LARGE:
        set_row_result(downloading, "Too large for this build (limit 1024 MB)", true);
        report_result(downloading, "Download too large");
        break;
    default:
        set_row_result(downloading, "Download failed", true);
        report_result(downloading, "Download failed");
        break;
    }
    InvalidateRect(w, NULL, FALSE);
}

static void start_install(HWND w, unsigned index, const char *file)
{
    if (install_process) {
        set_row_result(index, "Another app is being installed", true);
        return;
    }
    const StoreApp *app = &catalog->apps[index];
    WCHAR path[MAX_PATH], parameters[MAX_PATH + 40];
    const WCHAR *program = path, *args = NULL;
    if (!MultiByteToWideChar(CP_UTF8, 0, file, -1, path, ARRAYSIZE(path))) return;
    size_t length = strlen(file);
    if (app->kind == KIND_ARCHIVE) {
        WCHAR filename[MAX_PATH];
        if (!MultiByteToWideChar(CP_UTF8, 0, app->file, -1, filename, ARRAYSIZE(filename))) return;
        program = NATIVE_SYSTEM L"winget.exe";
        swprintf(parameters, ARRAYSIZE(parameters), L"--install-cached-store %u \"%ls\"", index, filename);
        args = parameters;
    } else if (length >= 4 && !_stricmp(file + length - 4, ".msi")) {
        program = NATIVE_SYSTEM L"msiexec.exe";
        swprintf(parameters, ARRAYSIZE(parameters), L"/i \"%ls\"", path);
        args = parameters;
    }
    if (!SetTimer(w, INSTALL_TIMER, 100, NULL)) {
        set_row_result(index, "Could not start the installer", true);
        return;
    }
    SHELLEXECUTEINFOW launch = {
        .cbSize = sizeof(launch), .fMask = SEE_MASK_NOCLOSEPROCESS, .hwnd = w,
        .lpVerb = L"runas", .lpFile = program, .lpParameters = args, .lpDirectory = L"C:\\Downloads",
        .nShow = SW_SHOWNORMAL,
    };
    if (!ShellExecuteExW(&launch) || !launch.hProcess) {
        DWORD error = GetLastError();
        KillTimer(w, INSTALL_TIMER);
        set_row_result(index, error == ERROR_CANCELLED ? "" : "Could not start the installer",
                       error != ERROR_CANCELLED);
        return;
    }
    install_process = launch.hProcess;
    installing = index;
    set_row_result(index, app->kind == KIND_ARCHIVE ? "Unpacking with 7-Zip..." : "Installing...", false);
}

static void poll_install(HWND w)
{
    if (!install_process || WaitForSingleObject(install_process, 0) == WAIT_TIMEOUT) return;
    DWORD code = 1;
    GetExitCodeProcess(install_process, &code);
    CloseHandle(install_process);
    install_process = NULL;
    KillTimer(w, INSTALL_TIMER);
    bool success = !code || code == 1641 || code == 3010;
    set_row_result(installing, success ? "" : "Installation failed", !success);
    report_result(installing, success ? "Installed" : "Installation failed");
    rebuild_rows();
    InvalidateRect(w, NULL, FALSE);
}

static BOOL request_install(HWND w, LPCWSTR name)
{
    if (!catalog || refresh_process || install_process || download_process) return FALSE;
    for (int i = 0; i < catalog->count; ++i) {
        const StoreApp *app = &catalog->apps[i];
        WCHAR candidate[STORE_INSTALL_NAME_CAP];
        if (!MultiByteToWideChar(CP_UTF8, 0, app->name, -1, candidate, ARRAYSIZE(candidate)) ||
            lstrcmpiW(candidate, name)) continue;
        char path[MAX_PATH];
        unsigned action = row_button((unsigned)i, path);
        if (action == BTN_GET) start_download(w, (unsigned)i);
        else if (action == BTN_INSTALL) start_install(w, (unsigned)i, path);
        else report_result((unsigned)i, action == BTN_RUN ? "Downloaded already" : "Installed already");
        if (action == BTN_GET && !download_process) report_result((unsigned)i, "Could not start the download");
        if (action == BTN_INSTALL && !install_process) report_result((unsigned)i, "Could not start the installer");
        InvalidateRect(w, NULL, FALSE);
        return TRUE;
    }
    return FALSE;
}

static void read_row(void *unused, unsigned index, StoreRowView *row)
{
    (void)unused;
    unsigned ordinal = visible[index];
    const StoreApp *app = &catalog->apps[ordinal];
    char path[MAX_PATH];
    unsigned button = row_button(ordinal, path);
    bool busy = install_process && installing == ordinal;
    const StoreBadge *badge = store_badge(badges, app->name);
    static char badge_label[48], status[96];
    if (!badge)
        badge_label[0] = 0;
    else if (badge->result != BADGE_PASSED)
        strcpy(badge_label, "Failed last nightly");
    else if (badge->rating)
        snprintf(badge_label, sizeof(badge_label), "Verified: %s", badge->rating);
    else
        strcpy(badge_label, "Verified");
    if (row_result[ordinal].text[0])
        snprintf(status, sizeof(status), "%s", row_result[ordinal].text);
    else if (button == BTN_OPEN || (button == BTN_NONE && !busy))
        snprintf(status, sizeof(status), "Installed  -  %s", app->note);
    else if (app->size_mb)
        snprintf(status, sizeof(status), "%u MB  -  %s", app->size_mb, app->note);
    else
        snprintf(status, sizeof(status), "%s", app->note);
    *row = (StoreRowView){
        .color = app->color,
        .button = button,
        .flags = (busy && app->kind == KIND_ARCHIVE ? STORE_ROW_UNPACKING : 0) |
                 (row_result[ordinal].failed ? STORE_ROW_BAD_STATUS : 0) |
                 (badge && badge->result == BADGE_PASSED ? STORE_ROW_BADGE_PASSED : 0),
        .name = app->name,
        .publisher = app->publisher,
        .summary = app->summary,
        .label = app->label,
        .badge = badge_label,
        .status = status,
    };
}

static void draw_icon(void *unused, int x, int y, int size)
{
    (void)unused;
    if (store_icon)
        DrawIconEx(dc, px(x), px(y), store_icon, px(size), px(size), 0, NULL, DI_NORMAL);
}

static bool refresh_store_icon(void)
{
    int size = px(NOVA_WM_STORE_ICON_SIDE);
    if (!ShellIconSetTrack(icon_set) && size == icon_size) return false;
    icon_size = size;
    HICON icon = ShellIconSetStock(icon_set, SHELL_ICON_BEAM_DIR L"\\app-store.ico", size);
    if (!icon) return false;
    if (store_icon) DestroyIcon(store_icon);
    store_icon = icon;
    return true;
}

static int maximum(GdiRect c)
{
    int last = (int)visible_count * STORE_ROW + 12 - (c.h - STORE_HEAD);
    return last > 0 ? last : 0;
}

static bool update_control(DWORD code, NovaUpdateStatus *status)
{
    HANDLE endpoint = CreateFileW(NOVA_UPDATE_DEVICE, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (endpoint == INVALID_HANDLE_VALUE) return false;
    DWORD bytes = 0;
    DWORD size = status ? sizeof(*status) : 0;
    bool ok = DeviceIoControl(endpoint, code, NULL, 0, status, size, &bytes, NULL) && bytes == size;
    DWORD error = GetLastError();
    CloseHandle(endpoint);
    if (!ok) SetLastError(error);
    return ok;
}

static void poll_system_update(HWND w)
{
    bool completed = stage_process && WaitForSingleObject(stage_process, 0) != WAIT_TIMEOUT;
    if (completed) {
        DWORD result = 1;
        GetExitCodeProcess(stage_process, &result);
        CloseHandle(stage_process);
        stage_process = NULL;
        update_request_failed = result != 0;
    }
    NovaUpdateStatus status = {0};
    bool known = update_control(NOVA_UPDATE_QUERY, &status) && status.state <= NOVA_UPDATE_FAILED;
    if (completed || known != update_known || memcmp(&status, &system_update, sizeof(status))) {
        update_known = known;
        system_update = status;
        InvalidateRect(w, NULL, FALSE);
    }
}

static void enter_updates(HWND w)
{
    SetTimer(w, UPDATE_TIMER, 250, NULL);
    poll_system_update(w);
    if (update_known && !system_update.busy && system_update.state == NOVA_UPDATE_IDLE) {
        update_control(NOVA_UPDATE_CHECK, NULL);
        poll_system_update(w);
    }
}

static void select_category(HWND w, unsigned next)
{
    if (category == CAT_UPDATES && next != CAT_UPDATES && !stage_process) KillTimer(w, UPDATE_TIMER);
    category = next;
    scroll = 0;
    rebuild_rows();
    if (category == CAT_UPDATES) enter_updates(w);
}

static void request_system_update(HWND w, unsigned action)
{
    update_request_failed = false;
    poll_system_update(w);
    if (!update_known || system_update.busy || stage_process) return;
    if (action == UB_CHECK) {
        update_request_failed = !update_control(NOVA_UPDATE_CHECK, NULL);
        poll_system_update(w);
    } else if (action == UB_UPDATE && system_update.state == NOVA_UPDATE_AVAILABLE) {
        WCHAR image[MAX_PATH];
        DWORD length = GetModuleFileNameW(NULL, image, ARRAYSIZE(image));
        SHELLEXECUTEINFOW launch = {
            .cbSize = sizeof(launch), .fMask = SEE_MASK_NOCLOSEPROCESS, .hwnd = w,
            .lpVerb = L"runas", .lpFile = image, .lpParameters = L"--stage-system-update", .nShow = SW_HIDE,
        };
        if (length && length < ARRAYSIZE(image) && ShellExecuteExW(&launch)) stage_process = launch.hProcess;
        else update_request_failed = !length || length >= ARRAYSIZE(image) || GetLastError() != ERROR_CANCELLED;
    } else if (action == UB_RESTART && system_update.state == NOVA_UPDATE_READY) {
        update_request_failed = !ExitWindowsEx(EWX_REBOOT, 0);
    }
    InvalidateRect(w, NULL, FALSE);
}

static void update_size(uint64_t bytes, char buffer[24])
{
    static const char *const unit[] = {"KB", "MB", "GB"};
    if (bytes < 1024) {
        snprintf(buffer, 24, "%u bytes", (unsigned)bytes);
        return;
    }
    unsigned index = bytes >= (UINT64_C(1) << 30) ? 2 : bytes >= (UINT64_C(1) << 20) ? 1 : 0;
    unsigned shift = 10 * (index + 1);
    uint64_t scale = UINT64_C(1) << shift;
    unsigned digits = (unsigned)((bytes / scale) * 10 + ((bytes % scale) * 10 + scale / 2) / scale);
    snprintf(buffer, 24, "%u.%u %s", digits / 10, digits % 10, unit[index]);
}

static void describe_system_update(NovaWmStoreHeader *header)
{
    char *out = header->update_status;
    size_t capacity = sizeof(header->update_status);
    const NovaUpdateStatus *status = &system_update;
    header->update_button = UB_CHECK;
    if (!update_known) {
        header->flags |= STORE_UPDATE_BAD;
        snprintf(out, capacity, "The update service is unavailable.");
        return;
    }
    snprintf(header->installed_version, sizeof(header->installed_version), "This PC has NovaOS %s", status->installed);
    snprintf(header->update_notice, sizeof(header->update_notice), "%s", status->notice);
    snprintf(header->update_channel, sizeof(header->update_channel), "Updates come from %s", status->channel);
    if (stage_process || status->busy) {
        header->update_button = UB_NONE;
        if (stage_process || status->state == NOVA_UPDATE_DOWNLOADING) header->flags |= STORE_UPDATE_DOWNLOADING;
        if (status->state == NOVA_UPDATE_DOWNLOADING) {
            char received[24], size[24];
            update_size(status->received, received);
            update_size(status->size, size);
            snprintf(out, capacity, "%s  -  %s of %s", status->step, received, size);
        } else {
            snprintf(out, capacity, "%s", stage_process ? "Starting the updater..." : "Checking for a newer NovaOS...");
        }
        return;
    }
    if (status->state == NOVA_UPDATE_AVAILABLE) header->update_button = UB_UPDATE;
    if (status->state == NOVA_UPDATE_READY) header->update_button = UB_RESTART;
    if (update_pressed == header->update_button) header->flags |= STORE_UPDATE_PRESSED;
    if (update_request_failed) {
        header->flags |= STORE_UPDATE_BAD;
        snprintf(out, capacity, "Could not start the update operation.");
        return;
    }
    switch (status->state) {
    case NOVA_UPDATE_CURRENT:
        snprintf(out, capacity, "NovaOS %s is up to date.", status->installed);
        break;
    case NOVA_UPDATE_AVAILABLE: {
        char size[24];
        update_size(status->size, size);
        snprintf(out, capacity, "NovaOS %s is available (%s)%s%s", status->version, size,
                 status->notes[0] ? ": " : ".", status->notes);
        break;
    }
    case NOVA_UPDATE_READY:
        snprintf(out, capacity, "NovaOS %s is ready: restart to finish the update.", status->version);
        break;
    case NOVA_UPDATE_FAILED:
        header->flags |= STORE_UPDATE_BAD;
        snprintf(out, capacity, "%s", status->error);
        break;
    default:
        snprintf(out, capacity, "Check whether a newer NovaOS is out.");
        break;
    }
}

static void paint(HWND w)
{
    refresh_store_icon();
    PAINTSTRUCT ps;
    dc = BeginPaint(w, &ps);
    update = ps.rcPaint;
    GdiRect c = client(w);
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    GdiSetClip(c);
    GdiFillRect(c, UI_BG);
    displayed_update_button = UB_NONE;
    if (c.w >= 500 && c.h > STORE_HEAD) {
        NovaWmStoreHeader header = {
            .category = category, .count = visible_count,
            .flags = refresh_process ? STORE_REFRESHING : 0,
        };
        snprintf(header.catalog_status, sizeof(header.catalog_status), "%s", message);
        snprintf(header.count_text, sizeof(header.count_text), "%u app%s", visible_count,
                 visible_count == 1 ? "" : "s");
        if (badges)
            snprintf(header.nightly, sizeof(header.nightly), "Nightly %s", badges->date);
        if (scroll > maximum(c))
            scroll = maximum(c);
        GdiRect bar = StoreBarRect(c);
        header.bar = (NovaWmScrollPaint){
            .x = bar.x,
            .y = bar.y,
            .width = bar.w,
            .height = bar.h,
            .max = (int)visible_count * STORE_ROW + 12,
            .page = bar.h,
            .pos = scroll,
        };
        if (category == CAT_UPDATES) {
            describe_system_update(&header);
            displayed_update_button = header.update_button;
        }
        StorePaintView(&header, c, read_row, NULL, draw_icon, NULL);
    }
    SelectObject(dc, old);
    EndPaint(w, &ps);
}

static bool hit(GdiRect r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

static void click(HWND w, int x, int y)
{
    GdiRect c = client(w);
    if (update_pressed) {
        unsigned action = update_pressed;
        update_pressed = UB_NONE;
        if (category == CAT_UPDATES && action == displayed_update_button &&
            hit(StoreUpdateButtonRect(StoreListRect(c, false)), x, y))
            request_system_update(w, action);
    } else if (category != CAT_UPDATES && hit(StoreRefreshRect(c), x, y)) {
        refresh_catalog(w);
    } else if (x < STORE_SIDE) {
        for (int i = 0; i < CAT_COUNT; ++i)
            if (hit(StoreCategoryRect(i), x, y)) {
                select_category(w, (unsigned)i);
                break;
            }
    } else if (category != CAT_UPDATES) {
        GdiRect list = StoreListRect(c, maximum(c) > 0);
        int offset = y - list.y - 6 + scroll;
        if (offset >= 0 && y >= list.y && y < list.y + list.h) {
            unsigned index = (unsigned)(offset / STORE_ROW);
            if (index < visible_count &&
                hit(StoreButtonRect(list, StoreRowY(list, (int)index, scroll)), x, y)) {
                unsigned ordinal = visible[index];
                char path[MAX_PATH];
                unsigned button = row_button(ordinal, path);
                if (refresh_process) set_row_result(ordinal, "Wait for catalog refresh", false);
                else if (button == BTN_GET) start_download(w, ordinal);
                else if (button == BTN_CANCEL && SetEvent(download_cancel))
                    set_row_result(ordinal, "Cancelling...", false);
                else if (button == BTN_INSTALL && !(install_process && installing == ordinal))
                    start_install(w, ordinal, path);
                else if (button == BTN_OPEN || button == BTN_RUN) {
                    WCHAR executable[MAX_PATH], folder[MAX_PATH];
                    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, executable, ARRAYSIZE(executable))) return;
                    *strrchr(path, '\\') = 0;
                    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, folder, ARRAYSIZE(folder))) return;
                    SHELLEXECUTEINFOW launch = {
                        .cbSize = sizeof(launch), .hwnd = w, .lpVerb = L"open", .lpFile = executable,
                        .lpDirectory = folder, .nShow = SW_SHOWNORMAL,
                    };
                    bool opened = ShellExecuteExW(&launch);
                    set_row_result(ordinal, opened ? "" : "Could not open the app", !opened);
                }
            }
        }
    }
    InvalidateRect(w, NULL, FALSE);
}

static void fonts(HWND w)
{
    UINT current = GetDpiForWindow(w);
    dpi = current ? current : 96;
    if (font)
        DeleteObject(font);
    if (bold)
        DeleteObject(bold);
    if (heading)
        DeleteObject(heading);
    font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY,
                       DEFAULT_PITCH, L"Inter");
    bold = CreateFontW(-px(13), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY,
                       DEFAULT_PITCH, L"Inter");
    heading = CreateFontW(-px(24), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY,
                          DEFAULT_PITCH, L"Inter");
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COPYDATA: {
        const COPYDATASTRUCT *data = (const COPYDATASTRUCT *)lp;
        if (!data || data->dwData != STORE_COPY_INSTALL_NAME || !data->lpData ||
            data->cbData < 2 * sizeof(WCHAR) || data->cbData % sizeof(WCHAR) ||
            data->cbData > STORE_INSTALL_NAME_CAP * sizeof(WCHAR)) return FALSE;
        const WCHAR *name = data->lpData;
        unsigned length = data->cbData / sizeof(WCHAR);
        if (name[length - 1] || wcsnlen(name, length) != length - 1 || pending_install[0]) return FALSE;
        memcpy(pending_install, name, data->cbData);
        if (!PostMessageW(w, INSTALL_REQUEST, 0, 0)) {
            pending_install[0] = 0;
            return FALSE;
        }
        return TRUE;
    }
    case INSTALL_REQUEST:
        if (pending_install[0]) {
            request_install(w, pending_install);
            pending_install[0] = 0;
        }
        return 0;
    case STORE_WM_COMMAND:
        if (wp == STORE_REFRESH) {
            refresh_catalog(w);
            return TRUE;
        }
        if (wp == STORE_UPDATES) {
            select_category(w, CAT_UPDATES);
            InvalidateRect(w, NULL, FALSE);
        } else if (wp != STORE_OPEN) {
            return FALSE;
        }
        ShowWindow(w, IsIconic(w) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(w);
        return TRUE;
    case WM_PAINT:
        paint(w);
        return 0;
    case WM_LBUTTONDOWN:
        if (category == CAT_UPDATES && displayed_update_button &&
            hit(StoreUpdateButtonRect(StoreListRect(client(w), false)),
                logical((short)LOWORD(lp)), logical((short)HIWORD(lp)))) {
            update_pressed = displayed_update_button;
            SetCapture(w);
            InvalidateRect(w, NULL, FALSE);
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        click(w, logical((short)LOWORD(lp)), logical((short)HIWORD(lp)));
        if (GetCapture() == w) ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        if (update_pressed) {
            update_pressed = UB_NONE;
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_F5) {
            refresh_catalog(w);
            return 0;
        }
        break;
    case WM_SETTINGCHANGE:
        if (refresh_store_icon()) InvalidateRect(w, NULL, FALSE);
        break;
    case WM_TIMER:
        if (wp == ICON_SET_TIMER) {
            if (refresh_store_icon()) InvalidateRect(w, NULL, FALSE);
            return 0;
        }
        if (wp == REFRESH_TIMER) {
            poll_refresh(w);
            return 0;
        }
        if (wp == INSTALL_TIMER) {
            poll_install(w);
            return 0;
        }
        if (wp == DOWNLOAD_TIMER) {
            poll_download(w);
            return 0;
        }
        if (wp == UPDATE_TIMER) {
            poll_system_update(w);
            if (category != CAT_UPDATES && !stage_process) KillTimer(w, UPDATE_TIMER);
            return 0;
        }
        break;
    case WM_MOUSEWHEEL:
        scroll -= 3 * STORE_ROW * (short)HIWORD(wp) / WHEEL_DELTA;
        if (scroll < 0)
            scroll = 0;
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        fonts(w);
        SetWindowPos(w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        InvalidateRect(w, NULL, FALSE);
        break;
    case WM_DESTROY:
        if (refresh_process) {
            CloseHandle(refresh_process);
            refresh_process = NULL;
            KillTimer(w, REFRESH_TIMER);
        }
        if (install_process) {
            CloseHandle(install_process);
            install_process = NULL;
            KillTimer(w, INSTALL_TIMER);
        }
        if (download_process) {
            SetEvent(download_cancel);
            CloseHandle(download_cancel);
            CloseHandle(download_process);
            KillTimer(w, DOWNLOAD_TIMER);
        }
        KillTimer(w, UPDATE_TIMER);
        KillTimer(w, ICON_SET_TIMER);
        if (stage_process) CloseHandle(stage_process);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--stage-system-update"))
        return update_control(NOVA_UPDATE_STAGE, NULL) ? 0 : 1;
    bool updates = argc == 2 && !strcmp(argv[1], "--updates");
    bool refresh = argc == 2 && !strcmp(argv[1], "--refresh");
    bool install = argc == 3 && !strcmp(argv[1], "--install");
    bool background = refresh || install || (argc == 2 && !strcmp(argv[1], "--background"));
    load_catalog();
    rebuild_rows();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW cls = {
        .lpfnWndProc = window_proc,
        .hInstance = instance,
        .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)),
        .lpszClassName = STORE_WINDOW_CLASS,
    };
    if (!RegisterClassW(&cls))
        return 1;
    UINT system_dpi = GetDpiForSystem();
    if (system_dpi)
        dpi = system_dpi;
    RECT frame = {0, 0, px(820), px(540)};
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    HWND w =
        CreateWindowExW(0, cls.lpszClassName, L"App Store", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                        frame.right - frame.left, frame.bottom - frame.top, NULL, NULL, instance, NULL);
    if (!w)
        return 1;
    fonts(w);
    SetTimer(w, ICON_SET_TIMER, 1000, NULL);
    if (updates) select_category(w, CAT_UPDATES);
    ShowWindow(w, background ? SW_SHOWNOACTIVATE : SW_SHOW);
    if (refresh) refresh_catalog(w);
    if (install) {
        int count;
        LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &count);
        BOOL accepted = args && count == 3 && request_install(w, args[2]);
        if (args) LocalFree(args);
        if (!accepted) {
            DestroyWindow(w);
            return 1;
        }
    }
    UpdateWindow(w);
    MSG msg;
    BOOL result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (font)
        DeleteObject(font);
    if (bold)
        DeleteObject(bold);
    if (heading)
        DeleteObject(heading);
    if (store_icon)
        DestroyIcon(store_icon);
    free(catalog);
    free(badges);
    return result < 0;
}
