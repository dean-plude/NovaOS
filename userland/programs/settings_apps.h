/* Installed apps is per user. The deployment tool owns package removal. */
#define RECT SETTINGS_RECT
#define UiPaintButton paint_ethernet_button
#include "../../kernel/apps/settings_apps_body.inc"
#undef UiPaintButton
#undef RECT

#define SETTINGS_PACKAGE_REPOSITORY L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages"

typedef struct {
    WCHAR full[300], logo[MAX_PATH];
    char name[64], detail[120];
} InstalledApp;

enum { SETTINGS_APP_LIMIT = NOVA_WM_SETTINGS_APPS_MAX_ROWS };
static struct {
    InstalledApp rows[SETTINGS_APP_LIMIT];
    unsigned count;
    WCHAR selected[300], confirm[300], removing[300];
    HANDLE job;
    char job_name[64], note[160];
} installed_apps;

static bool package_text(HKEY key, const WCHAR *property, WCHAR *text, DWORD capacity)
{
    DWORD type, bytes = capacity * sizeof(*text);
    if (RegQueryValueExW(key, property, NULL, &type, (BYTE *)text, &bytes) == ERROR_SUCCESS &&
        type == REG_SZ && bytes && bytes % sizeof(*text) == 0) {
        DWORD units = bytes / sizeof(*text);
        text[units < capacity ? units : capacity - 1] = 0;
        return text[0] != 0;
    }
    text[0] = 0;
    return false;
}

static void package_label(const WCHAR *text, char *label, int capacity)
{
    label[0] = 0;
    for (int units = lstrlenW(text); units > 0; --units) {
        int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, units,
                                        label, capacity - 1, NULL, NULL);
        if (bytes) {
            label[bytes] = 0;
            break;
        }
    }
}

static void package_logo(HKEY key, WCHAR logo[MAX_PATH])
{
    HKEY apps;
    if (RegOpenKeyExW(key, L"Applications", 0, KEY_READ, &apps) == ERROR_SUCCESS) {
        WCHAR id[128];
        DWORD size = ARRAYSIZE(id);
        HKEY app;
        if (RegEnumKeyExW(apps, 0, id, &size, NULL, NULL, NULL, NULL) == ERROR_SUCCESS &&
            RegOpenKeyExW(apps, id, 0, KEY_READ, &app) == ERROR_SUCCESS) {
            package_text(app, L"Logo", logo, MAX_PATH);
            RegCloseKey(app);
        }
        RegCloseKey(apps);
    }
    if (!logo[0]) package_text(key, L"Logo", logo, MAX_PATH);
}

static int installed_app_index(const WCHAR *full)
{
    if (full[0])
        for (unsigned i = 0; i < installed_apps.count; ++i)
            if (!lstrcmpiW(full, installed_apps.rows[i].full)) return (int)i;
    return -1;
}

static bool refresh_installed_apps(void)
{
    HKEY repo;
    unsigned count = 0;
    bool changed = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, SETTINGS_PACKAGE_REPOSITORY, 0, KEY_READ, &repo) == ERROR_SUCCESS) {
        for (DWORD index = 0; count < SETTINGS_APP_LIMIT; ++index) {
            InstalledApp row = {0};
            DWORD size = ARRAYSIZE(row.full);
            LONG status = RegEnumKeyExW(repo, index, row.full, &size, NULL, NULL, NULL, NULL);
            if (status == ERROR_MORE_DATA) continue;
            if (status != ERROR_SUCCESS) break;
            HKEY key;
            if (RegOpenKeyExW(repo, row.full, 0, KEY_READ, &key) != ERROR_SUCCESS) continue;
            DWORD framework = 0, type, bytes = sizeof(framework);
            bool is_framework = RegQueryValueExW(key, L"Framework", NULL, &type, (BYTE *)&framework,
                                                &bytes) == ERROR_SUCCESS && type == REG_DWORD && framework;
            if (!is_framework) {
                WCHAR text[300];
                if (!package_text(key, L"DisplayName", text, ARRAYSIZE(text))) {
                    lstrcpyW(text, row.full);
                    WCHAR *separator = wcschr(text, L'_');
                    if (separator) *separator = 0;
                }
                package_label(text, row.name, sizeof(row.name));
                char publisher[64], version[24];
                package_text(key, L"PublisherDisplayName", text, ARRAYSIZE(text));
                package_label(text, publisher, sizeof(publisher));
                package_text(key, L"Version", text, ARRAYSIZE(text));
                package_label(text, version, sizeof(version));
                snprintf(row.detail, sizeof(row.detail), "%s%s%s", publisher,
                         publisher[0] && version[0] ? "  -  " : "", version);
                package_logo(key, row.logo);
                if (count >= installed_apps.count ||
                    memcmp(&installed_apps.rows[count], &row, sizeof(row))) {
                    installed_apps.rows[count] = row;
                    changed = true;
                }
                ++count;
            }
            RegCloseKey(key);
        }
        RegCloseKey(repo);
    }
    changed |= count != installed_apps.count;
    installed_apps.count = count;
    if (installed_app_index(installed_apps.selected) < 0) installed_apps.selected[0] = 0;
    if (installed_app_index(installed_apps.confirm) < 0) installed_apps.confirm[0] = 0;
    return changed;
}

static bool installed_app_removing(const InstalledApp *row)
{
    return installed_apps.job && !lstrcmpiW(row->full, installed_apps.removing);
}

static void installed_apps_report(const WCHAR *name, const char *action, DWORD status)
{
    char identity[300], message[384];
    package_label(name, identity, sizeof(identity));
    snprintf(message, sizeof(message), "[SETTINGS] Apps: %s %s (%lu)\n", identity, action,
             (unsigned long)status);
    OutputDebugStringA(message);
}

static void confirm_installed_app(const InstalledApp *row)
{
    lstrcpyW(installed_apps.confirm, row->full);
    char identity[300], message[340];
    package_label(row->full, identity, sizeof(identity));
    snprintf(message, sizeof(message), "[SETTINGS] Apps: uninstall %s?\n", identity);
    OutputDebugStringA(message);
}

static bool plain_package_identity(const WCHAR *name)
{
    if (!name[0]) return false;
    for (const WCHAR *c = name; *c; ++c)
        if (!((*c >= L'a' && *c <= L'z') || (*c >= L'A' && *c <= L'Z') ||
              (*c >= L'0' && *c <= L'9') || *c == L'.' || *c == L'-' || *c == L'_')) return false;
    return true;
}

static void uninstall_app(const InstalledApp *row)
{
    installed_apps.confirm[0] = 0;
    if (installed_apps.job) return;
    DWORD status = ERROR_INVALID_NAME;
    if (plain_package_identity(row->full)) {
#ifdef _WIN64
        static const WCHAR appx[] = L"C:\\Windows\\System32\\appx.exe";
#else
        static const WCHAR appx[] = L"C:\\Windows\\Sysnative\\appx.exe";
#endif
        WCHAR command[380];
        swprintf(command, ARRAYSIZE(command), L"\"%ls\" remove-user \"%ls\"", appx, row->full);
        STARTUPINFOW startup = {.cb = sizeof(startup)};
        PROCESS_INFORMATION process;
        if (CreateProcessW(appx, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL,
                           &startup, &process)) {
            CloseHandle(process.hThread);
            installed_apps.job = process.hProcess;
            lstrcpyW(installed_apps.removing, row->full);
            strcpy(installed_apps.job_name, row->name);
            snprintf(installed_apps.note, sizeof(installed_apps.note), "Uninstalling %s...", row->name);
            installed_apps_report(row->full, "uninstalling", ERROR_SUCCESS);
            return;
        }
        status = GetLastError();
    }
    snprintf(installed_apps.note, sizeof(installed_apps.note), "%s could not be uninstalled (appx: %lu).",
             row->name, (unsigned long)status);
}

static bool poll_installed_apps(bool visible)
{
    bool completed = installed_apps.job && WaitForSingleObject(installed_apps.job, 0) == WAIT_OBJECT_0;
    if (completed) {
        DWORD status = ERROR_GEN_FAILURE;
        GetExitCodeProcess(installed_apps.job, &status);
        CloseHandle(installed_apps.job);
        installed_apps.job = NULL;
        if (status)
            snprintf(installed_apps.note, sizeof(installed_apps.note), "%s could not be uninstalled (appx: %lu).",
                     installed_apps.job_name, (unsigned long)status);
        else
            snprintf(installed_apps.note, sizeof(installed_apps.note), "%s was uninstalled.", installed_apps.job_name);
        installed_apps_report(installed_apps.removing, status ? "not uninstalled" : "uninstalled", status);
    }
    return visible && (refresh_installed_apps() || completed);
}

static void paint_installed_app_logo(void *context, int x, int y)
{
    const InstalledApp *row = context;
    int size = NOVA_WM_SETTINGS_APPS_ICON_SIDE;
    GdiRect box = SETTINGS_RECT(x, y, size, size);
    if (!GdiInClip(box)) return;
    if (gdiplus && row->logo[0]) {
        GpImage *image = NULL;
        if (!GdipLoadImageFromFile(row->logo, &image)) {
            GpGraphics *graphics = NULL;
            int result = GdipCreateFromHDC(dc, &graphics);
            if (!result) {
                BackgroundPreview draw = {.graphics = graphics};
                if (preview_clip(&draw, box)) preview_image(&draw, box, image);
                GdipDeleteGraphics(graphics);
            }
            GdipDisposeImage(image);
            if (!result) return;
        }
    }
    AppDrawGlyph(GL_WINDOWS, x + 4, y + 4, 24, UI_TEXT2);
}

static void paint_installed_apps(int x, int y, int w)
{
    SettingsPaintAppsIntro(x, y);
    uint32_t first, count;
    SettingsAppsVisibleRows(installed_apps.count, active_clip.y - y,
                            active_clip.y + active_clip.h - y, &first, &count);
    for (unsigned i = first; i < first + count; ++i) {
        InstalledApp *item = &installed_apps.rows[i];
        NovaWmSettingsAppsRow row = {0};
        strcpy(row.name, item->name);
        strcpy(row.detail, item->detail);
        if (!lstrcmpiW(installed_apps.selected, item->full)) row.flags |= NOVA_WM_SETTINGS_APP_SELECTED;
        if (!lstrcmpiW(installed_apps.confirm, item->full)) row.flags |= NOVA_WM_SETTINGS_APP_CONFIRM;
        if (installed_app_removing(item)) row.flags |= NOVA_WM_SETTINGS_APP_RUNNING;
        SettingsPaintAppsRow(&row, x, y + SETTINGS_APPS_INTRO_H, w, i, paint_installed_app_logo, item);
    }
    SettingsPaintAppsFooter(installed_apps.count, installed_apps.note, x, y);
}

static void installed_apps_click(int x, int y, int w, int mx, int my)
{
    y += SETTINGS_APPS_INTRO_H;
    for (unsigned i = 0; i < installed_apps.count; ++i) {
        InstalledApp *row = &installed_apps.rows[i];
        if (installed_app_removing(row)) continue;
        bool confirming = !lstrcmpiW(installed_apps.confirm, row->full);
        if (inside(SettingsAppsUninstallButton(x, y, w, i), mx, my)) {
            lstrcpyW(installed_apps.selected, row->full);
            if (confirming) uninstall_app(row);
            else confirm_installed_app(row);
            return;
        }
        if (confirming && inside(SettingsAppsCancelButton(x, y, w, i), mx, my)) {
            installed_apps.confirm[0] = 0;
            return;
        }
    }
}

static bool installed_apps_key(WPARAM key)
{
    int confirm = installed_app_index(installed_apps.confirm);
    if (confirm >= 0 && (key == VK_ESCAPE || key == VK_RETURN)) {
        if (key == VK_RETURN) uninstall_app(&installed_apps.rows[confirm]);
        else installed_apps.confirm[0] = 0;
        return true;
    }
    int selected = installed_app_index(installed_apps.selected);
    if (key == VK_DELETE && selected >= 0 && !installed_app_removing(&installed_apps.rows[selected])) {
        confirm_installed_app(&installed_apps.rows[selected]);
        return true;
    }
    if (!installed_apps.count || (key != VK_UP && key != VK_DOWN)) return false;
    if (key == VK_DOWN && selected + 1 < (int)installed_apps.count) ++selected;
    if (key == VK_UP && selected > 0) --selected;
    if (selected >= 0) {
        lstrcpyW(installed_apps.selected, installed_apps.rows[selected].full);
        installed_apps.confirm[0] = 0;
    }
    return true;
}
