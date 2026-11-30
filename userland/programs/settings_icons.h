/* Discover, preview, install and select the desktop icon sets. */
#pragma once

#include "explorer/icon_set.h"
#include <wchar.h>

#define NOVA_SETTINGS_ICON_WIN32
#define UiPaintButton paint_ethernet_button
#include "../../kernel/apps/settings_icons.inc"
#undef UiPaintButton
#undef NOVA_SETTINGS_ICON_WIN32

#ifndef FILE_ATTRIBUTE_REPARSE_POINT
#define FILE_ATTRIBUTE_REPARSE_POINT 0x0400
#endif

typedef struct {
    WCHAR name[MAX_PATH];
    char label[NOVA_WM_SETTINGS_BACKGROUND_NAME_CAP];
    HICON previews[NOVA_WM_SETTINGS_ICONS_PREVIEWS];
} SettingsIconPack;

typedef struct {
    WCHAR path[MAX_PATH];
    char label[NOVA_WM_SETTINGS_BACKGROUND_NAME_CAP], folder[MAX_PATH];
} SettingsIconCandidate;

static const LPCWSTR icon_locations[] = {L"C:\\Downloads", L"C:\\Documents", L"C:\\Desktop", L"C:\\Pictures"};
static const LPCWSTR icon_previews[] = {
    L"file-explorer.ico", L"terminal.ico", L"settings.ico", L"web.ico", L"photos.ico", L"notepad.ico",
};
_Static_assert(ARRAYSIZE(icon_previews) == NOVA_WM_SETTINGS_ICONS_PREVIEWS, "Preview icon count");

static SettingsIconPack icon_packs[NOVA_WM_SETTINGS_ICONS_MAX_SETS];
static SettingsIconCandidate icon_candidates[NOVA_WM_SETTINGS_ICONS_MAX_CANDIDATES];
static unsigned icon_pack_count, icon_candidate_count;
static WCHAR active_icon_pack[MAX_PATH], pending_icon_pack[MAX_PATH];
static HANDLE icon_install_worker;
static bool personalization_icons;

static bool icon_directory(const WIN32_FIND_DATAW *entry)
{
    return (entry->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
           !(entry->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
           lstrcmpW(entry->cFileName, L".") && lstrcmpW(entry->cFileName, L"..");
}

static void icon_label(LPCWSTR text, char *label, size_t capacity)
{
    label[0] = 0;
    for (int n = lstrlenW(text); n > 0; --n) {
        int written = WideCharToMultiByte(CP_UTF8, 0, text, n, label, (int)capacity - 1, NULL, NULL);
        if (written) { label[written] = 0; break; }
    }
}

static void release_icon_packs(void)
{
    for (unsigned i = 0; i < icon_pack_count; ++i)
        for (unsigned k = 0; k < ARRAYSIZE(icon_previews); ++k)
            if (icon_packs[i].previews[k]) DestroyIcon(icon_packs[i].previews[k]);
    icon_pack_count = icon_candidate_count = 0;
}

static void scan_icon_candidates(LPCWSTR folder, bool descend)
{
    WCHAR pattern[MAX_PATH];
    if (!ShellIconSetPath(pattern, folder, L"*")) return;
    WIN32_FIND_DATAW file;
    HANDLE search = FindFirstFileW(pattern, &file);
    if (search == INVALID_HANDLE_VALUE) return;
    do {
        WCHAR path[MAX_PATH], installed[MAX_PATH];
        if (!icon_directory(&file) || !ShellIconSetPath(path, folder, file.cFileName)) continue;
        if (ShellIconSetPath(installed, SHELL_ICON_SET_ROOT, file.cFileName) &&
            GetFileAttributesW(installed) == INVALID_FILE_ATTRIBUTES && ShellIconSetIsPack(path)) {
            SettingsIconCandidate *candidate = &icon_candidates[icon_candidate_count++];
            lstrcpyW(candidate->path, path);
            icon_label(file.cFileName, candidate->label, sizeof(candidate->label));
            icon_label(folder, candidate->folder, sizeof(candidate->folder));
        }
        if (descend && icon_candidate_count < ARRAYSIZE(icon_candidates)) scan_icon_candidates(path, false);
    } while (icon_candidate_count < ARRAYSIZE(icon_candidates) && FindNextFileW(search, &file));
    FindClose(search);
}

static void load_icon_packs(void)
{
    release_icon_packs();
    ShellIconSetTrack(active_icon_pack);
    icon_packs[0] = (SettingsIconPack){.label = "Built-in"};
    icon_pack_count = 1;
    WIN32_FIND_DATAW file;
    HANDLE search = FindFirstFileW(SHELL_ICON_SET_ROOT L"\\*", &file);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            WCHAR path[MAX_PATH];
            if (!icon_directory(&file) || !ShellIconSetPath(path, SHELL_ICON_SET_ROOT, file.cFileName) ||
                !ShellIconSetIsPack(path)) continue;
            SettingsIconPack *pack = &icon_packs[icon_pack_count++];
            *pack = (SettingsIconPack){0};
            lstrcpyW(pack->name, file.cFileName);
            icon_label(pack->name, pack->label, sizeof(pack->label));
        } while (icon_pack_count < ARRAYSIZE(icon_packs) && FindNextFileW(search, &file));
        FindClose(search);
    }
    for (unsigned i = 0; i < ARRAYSIZE(icon_locations) && icon_candidate_count < ARRAYSIZE(icon_candidates); ++i)
        scan_icon_candidates(icon_locations[i], true);
}

static bool choose_icon_pack(HWND owner, LPCWSTR name)
{
    if (!ShellIconSetWrite(name)) return false;
    lstrcpyW(active_icon_pack, name);
    HWND shell = GetShellWindow();
    if (shell) SendMessageTimeoutW(shell, WM_SETTINGCHANGE, 0, (LPARAM)personalization_key,
                                   SMTO_ABORTIFHUNG, 750, NULL);
    InvalidateRect(owner, NULL, FALSE);
    return true;
}

static bool directory_not_link(LPCWSTR path)
{
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
           !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

/* The elevated copy accepts the same source directories offered by the UI. */
static bool icon_install_path(LPCWSTR input, WCHAR path[MAX_PATH])
{
    DWORD length = GetFullPathNameW(input, MAX_PATH, path, NULL);
    if (!length || length >= MAX_PATH || !directory_not_link(path)) return false;
    for (unsigned i = 0; i < ARRAYSIZE(icon_locations); ++i) {
        int root_length = lstrlenW(icon_locations[i]);
        WCHAR root[32];
        if ((int)length <= root_length + 1 || path[root_length] != L'\\') continue;
        lstrcpynW(root, path, root_length + 1);
        if (lstrcmpiW(root, icon_locations[i]) || !directory_not_link(root)) continue;
        WCHAR *child = path + root_length + 1;
        WCHAR *split = wcschr(child, L'\\');
        if (!split) return true;
        if (!split[1] || wcschr(split + 1, L'\\')) return false;
        *split = 0;
        bool parent_ok = directory_not_link(path);
        *split = L'\\';
        return parent_ok;
    }
    return false;
}

static DWORD install_icon_pack(LPCWSTR input)
{
    WCHAR directory[MAX_PATH], destination[MAX_PATH], pattern[MAX_PATH];
    if (!icon_install_path(input, directory) || !ShellIconSetIsPack(directory) ||
        !ShellIconSetPath(destination, SHELL_ICON_SET_ROOT, picture_basename(directory)) ||
        !ShellIconSetPath(pattern, directory, L"*")) return ERROR_INVALID_DATA;
    if (!CreateDirectoryW(destination, NULL)) return GetLastError();

    WIN32_FIND_DATAW file;
    HANDLE search = FindFirstFileW(pattern, &file);
    unsigned copied = 0;
    DWORD result = search == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if ((file.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
                !ShellIconSetKnownFile(file.cFileName)) continue;
            WCHAR from[MAX_PATH], to[MAX_PATH];
            if (!ShellIconSetPath(from, directory, file.cFileName) ||
                !ShellIconSetPath(to, destination, file.cFileName)) {
                result = ERROR_INVALID_NAME;
                break;
            }
            if (!CopyFileW(from, to, TRUE)) {
                result = GetLastError();
                break;
            }
            ++copied;
        } while (FindNextFileW(search, &file));
        if (!result && GetLastError() != ERROR_NO_MORE_FILES) result = GetLastError();
        FindClose(search);
    }
    if (!result && copied) return ERROR_SUCCESS;
    if (copied && ShellIconSetPath(pattern, destination, L"*")) {
        search = FindFirstFileW(pattern, &file);
        if (search != INVALID_HANDLE_VALUE) {
            do {
                WCHAR path[MAX_PATH];
                if (!(file.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ShellIconSetKnownFile(file.cFileName) &&
                    ShellIconSetPath(path, destination, file.cFileName)) {
                    SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL);
                    DeleteFileW(path);
                }
            } while (FindNextFileW(search, &file));
            FindClose(search);
        }
    }
    RemoveDirectoryW(destination);
    return result ? result : ERROR_INVALID_DATA;
}

static int icon_install_command(void)
{
    int count;
    WCHAR **args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return (int)GetLastError();
    DWORD result = count == 3 ? install_icon_pack(args[2]) : ERROR_INVALID_PARAMETER;
    LocalFree(args);
    return (int)result;
}

static void icon_install_result(HWND owner, DWORD result, LPCWSTR pack)
{
    if (result || !choose_icon_pack(owner, pack))
        MessageBoxW(owner, L"The icon set could not be installed or selected.", L"Personalization", MB_OK | MB_ICONWARNING);
    if (personalization_icons) load_icon_packs();
    InvalidateRect(owner, NULL, FALSE);
}

static void start_icon_install(HWND owner, LPCWSTR source)
{
    if (icon_install_worker) return;
    WCHAR pack[MAX_PATH];
    lstrcpyW(pack, picture_basename(source));
    DWORD result = install_icon_pack(source);
    if (result == ERROR_ACCESS_DENIED) {
        WCHAR image[MAX_PATH], arguments[MAX_PATH + 32];
        DWORD length = GetModuleFileNameW(NULL, image, ARRAYSIZE(image));
        if (length && length < ARRAYSIZE(image) && !wcschr(source, L'"')) {
            swprintf(arguments, ARRAYSIZE(arguments), L"--install-icon-set \"%ls\"", source);
            SHELLEXECUTEINFOW launch = {.cbSize = sizeof(launch), .hwnd = owner, .fMask = SEE_MASK_NOCLOSEPROCESS,
                                        .lpVerb = L"runas", .lpFile = image, .lpParameters = arguments, .nShow = SW_HIDE};
            if (ShellExecuteExW(&launch)) {
                icon_install_worker = launch.hProcess;
                lstrcpyW(pending_icon_pack, pack);
                return;
            }
            if (GetLastError() == ERROR_CANCELLED) return;
        }
    }
    icon_install_result(owner, result, pack);
}

static void poll_icon_install(HWND owner)
{
    if (!icon_install_worker || WaitForSingleObject(icon_install_worker, 0) == WAIT_TIMEOUT) return;
    DWORD result;
    if (!GetExitCodeProcess(icon_install_worker, &result)) result = ERROR_INVALID_DATA;
    CloseHandle(icon_install_worker);
    icon_install_worker = NULL;
    icon_install_result(owner, result, pending_icon_pack);
}

static int icons_body_height(void)
{
    return SettingsIconsBodyHeight(icon_pack_count, icon_candidate_count);
}

static void paint_personalization_icons(int x, int top, int w)
{
    int y = top + SETTINGS_DISPLAY_CHIP_H + 16;
    SettingsPaintIconsHeader(x, y);
    for (unsigned i = 0; i < icon_pack_count; ++i) {
        GdiRect card = SettingsIconsCardRect(x, y, w, i);
        if (!GdiInClip(card)) continue;
        SettingsIconPack *pack = &icon_packs[i];
        SettingsPaintIconsCard(card, pack->label, !lstrcmpiW(pack->name, active_icon_pack));
        for (unsigned k = 0; k < ARRAYSIZE(icon_previews); ++k) {
            GdiRect icon = SettingsIconsPreviewRect(card, k);
            if (!pack->previews[k]) {
                WCHAR path[MAX_PATH];
                if (ShellIconSetPath(path, SHELL_ICON_BEAM_DIR, icon_previews[k]))
                    pack->previews[k] = ShellIconSetStock(pack->name, path, px(icon.w));
            }
            if (pack->previews[k])
                DrawIconEx(dc, px(icon.x), px(icon.y), pack->previews[k], px(icon.w), px(icon.h), 0, NULL, DI_NORMAL);
        }
    }
    int add_y = SettingsIconsAddY(y, icon_pack_count);
    SettingsPaintIconsAddHeading(x, add_y, icon_candidate_count == 0);
    for (unsigned i = 0; i < icon_candidate_count; ++i)
        SettingsPaintBackgroundAddRow(x, add_y + (int)i * SETTINGS_BACKGROUND_ADD_ROW_H,
                                      w, icon_candidates[i].label, icon_candidates[i].folder);
}

static void personalization_icons_click(HWND owner, int left, int top, int width, int x, int y)
{
    int body_y = top + SETTINGS_DISPLAY_CHIP_H + 16;
    for (unsigned i = 0; i < icon_pack_count; ++i) {
        if (!inside(SettingsIconsCardRect(left, body_y, width, i), x, y)) continue;
        if (!choose_icon_pack(owner, icon_packs[i].name))
            MessageBoxW(owner, L"The icon set could not be selected.", L"Personalization", MB_OK | MB_ICONWARNING);
        return;
    }
    int add_y = SettingsIconsAddY(body_y, icon_pack_count);
    for (unsigned i = 0; i < icon_candidate_count; ++i) {
        if (!inside(SettingsBackgroundAddButton(left, add_y + (int)i * SETTINGS_BACKGROUND_ADD_ROW_H, width), x, y))
            continue;
        start_icon_install(owner, icon_candidates[i].path);
        return;
    }
}
