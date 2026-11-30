/* Accounts uses NetUser and Userenv; admin forms run after AppInfo consent. */
#pragma once

#include <lmaccess.h>
#include <winsec.h>
#include <winternl.h>
#include <wchar.h>

__declspec(dllimport) BOOL WINAPI DeleteProfileW(LPCWSTR sid, LPCWSTR profile_path, LPCWSTR computer);

#define ACCOUNT_PROFILE_RETAINED 299 /* ERROR_PARTIAL_COPY */
#define GDI_LARGE_H 24
#define UI_ACCENT_BG GDI_C(0x00, 0x5a, 0x9e)
#define UiPaintButton paint_ethernet_button

static void account_paint_circle(int x, int y, int radius, GdiColor color)
{
    GdiRoundRect(SETTINGS_RECT(x - radius, y - radius, 2 * radius, 2 * radius), radius, color, GDI_TRANSPARENT);
}

static int account_large_width(const char *text)
{
    HGDIOBJ previous = SelectObject(dc, heading);
    int result = GdiTextW(text);
    SelectObject(dc, previous);
    return result;
}

static bool account_draw_photo(GdiRect rect, unsigned slot);

#define GdiFillCircle account_paint_circle
#define GdiTextLargeW account_large_width
#define SETTINGS_ACCOUNTS_DRAW_IMAGE account_draw_photo
#include "../../kernel/apps/settings_accounts.inc"
#undef SETTINGS_ACCOUNTS_DRAW_IMAGE
#undef GdiTextLargeW
#undef GdiFillCircle
#undef UiPaintButton
#undef UI_ACCENT_BG
#undef GDI_LARGE_H

typedef struct {
    WCHAR name[21];
    DWORD rid;
} AccountIdentity;

typedef struct {
    GdiRect rect;
    enum SettingsAccountAction action;
    unsigned index;
} AccountHit;

static struct {
    NovaWmSettingsAccountsInfo view;
    AccountIdentity current, others[NOVA_WM_SETTINGS_ACCOUNT_ROWS], target;
    AccountHit hits[2 * NOVA_WM_SETTINGS_ACCOUNT_ROWS + 12];
    unsigned hit_count;
    WCHAR input[3][257];
    bool have_user, manage, has_password, elevated_form;
    HANDLE child;
    unsigned child_action;
    DWORD exit_code;
} accounts;
static BackgroundPicture account_images[NOVA_WM_SETTINGS_ACCOUNT_ASSETS];

static bool account_image_set(unsigned slot, LPCWSTR path)
{
    BackgroundPicture *picture = &account_images[slot];
    if (!_wcsicmp(path, picture->path)) return false;
    if (picture->thumbnail) GdipDisposeImage(picture->thumbnail);
    *picture = (BackgroundPicture){0};
    lstrcpynW(picture->path, path, ARRAYSIZE(picture->path));
    return true;
}

static void account_images_clear(void)
{
    for (unsigned i = 0; i < ARRAYSIZE(account_images); ++i) account_image_set(i, L"");
}

static bool account_draw_photo(GdiRect rect, unsigned slot)
{
    if (slot >= ARRAYSIZE(account_images) || !account_images[slot].path[0]) return false;
    if (!gdiplus) {
        const GdiplusStartupInput input = {.version = 1};
        if (GdiplusStartup(&gdiplus, &input, NULL) != 0) return false;
    }
    if (!GdiInClip(rect)) return true;
    GpImage *image = picture_thumbnail(&account_images[slot]);
    if (!image) return false;
    BackgroundPreview draw = {0};
    if (GdipCreateFromHDC(dc, &draw.graphics)) return false;
    if (preview_clip(&draw, rect)) preview_image(&draw, rect, image);
    GdipDeleteGraphics(draw.graphics);
    return true;
}

static void account_wipe(void *memory, size_t bytes)
{
    volatile BYTE *p = memory;
    while (bytes--) *p++ = 0;
}

static bool account_admin(LPCWSTR user)
{
    DWORD read, total;
    LOCALGROUP_USERS_INFO_0 *groups;
    if (NetUserGetLocalGroups(NULL, user, 0, 0, (BYTE **)&groups, MAX_PREFERRED_LENGTH, &read, &total)) return false;
    bool admin = false;
    for (DWORD i = 0; i < read; ++i)
        if (!_wcsicmp(groups[i].lgrui0_name, L"Administrators")) admin = true;
    NetApiBufferFree(groups);
    return admin;
}

static bool account_elevated(void)
{
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    DWORD elevated = 0, bytes;
    BOOL known = GetTokenInformation(token, TokenElevation, &elevated, sizeof(elevated), &bytes);
    CloseHandle(token);
    return known && elevated;
}

static bool account_signed_in(DWORD rid, const DWORD *sessions, DWORD count)
{
    for (DWORD i = 0; i < count; ++i)
        if (sessions[i] == rid) return true;
    return false;
}

static bool account_sid(LPCWSTR name, LPWSTR *string)
{
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD sid_bytes = sizeof(sid), domain_chars = 64;
    WCHAR domain[64];
    SID_NAME_USE use;
    return LookupAccountNameW(NULL, name, sid, &sid_bytes, domain, &domain_chars, &use) &&
           ConvertSidToStringSidW(sid, string);
}

static void account_picture_path(LPCWSTR name, WCHAR path[MAX_PATH])
{
    LPWSTR sid = NULL;
    path[0] = 0;
    if (!account_sid(name, &sid)) return;
    WCHAR key[160];
    swprintf(key, ARRAYSIZE(key), L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\%ls", sid);
    LocalFree(sid);
    DWORD size = MAX_PATH * sizeof(WCHAR);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"Image192", RRF_RT_REG_SZ, NULL, path, &size)) path[0] = 0;
}

static void account_row(NovaWmSettingsAccountRow *row, const USER_INFO_20 *user, bool current,
                        bool admin, bool password, bool signed_in)
{
    WCHAR initial = user->usri20_name[0];
    row->initial = initial >= 'a' && initial <= 'z' ? initial - ('a' - 'A') : initial <= 127 ? initial : '?';
    LPCWSTR display = user->usri20_full_name[0] ? user->usri20_full_name : user->usri20_name;
    if (!WideCharToMultiByte(CP_UTF8, 0, display, -1, row->name, sizeof(row->name), NULL, NULL))
        WideCharToMultiByte(CP_UTF8, 0, user->usri20_name, -1, row->name, sizeof(row->name), NULL, NULL);
    const char *type = admin ? "Administrator" : "Standard user";
    if (current) snprintf(row->status, sizeof(row->status), "Local account  -  %s  -  %s",
                          type, password ? "Password set" : "No password");
    else snprintf(row->status, sizeof(row->status), "%s%s%s", type,
                  user->usri20_flags & UF_ACCOUNTDISABLE ? "  -  Disabled" : "",
                  signed_in ? "  -  Signed in" : "");
}

static bool account_read(void)
{
    WCHAR name[64];
    DWORD chars = ARRAYSIZE(name), read, total;
    USER_INFO_20 *users = NULL;
    if (!GetUserNameW(name, &chars) ||
        NetUserEnum(NULL, 20, 0, (BYTE **)&users, MAX_PREFERRED_LENGTH, &read, &total, NULL)) {
        accounts.have_user = false;
        return false;
    }

    BOOL previous = accounts.have_user;
    NovaWmSettingsAccountsInfo view = {0};
    memcpy(view.note, accounts.view.note, sizeof(view.note));
    accounts.have_user = false;
    accounts.manage = false;
    accounts.has_password = false;
    DWORD sessions[32], bytes = 0;
    if (NtNovaAccount(NOVA_ACCOUNT_SESSIONS, NULL, 0, sessions, sizeof(sessions), &bytes) ||
        bytes > sizeof(sessions)) bytes = 0;
    bool images_changed = false;
    for (DWORD i = 0; i < read; ++i) {
        const USER_INFO_20 *entry = &users[i];
        AccountIdentity identity = { .rid = entry->usri20_user_id };
        lstrcpynW(identity.name, entry->usri20_name, ARRAYSIZE(identity.name));
        bool admin = account_admin(identity.name);
        bool current = !_wcsicmp(identity.name, name);
        if (!current && view.count == ARRAYSIZE(accounts.others)) continue;
        WCHAR photo[MAX_PATH];
        account_picture_path(identity.name, photo);
        images_changed |= account_image_set(current ? 0 : view.count + 1, photo);
        if (current) {
            NOVA_ACCOUNT_REQUEST request = { .Rid = identity.rid };
            NOVA_ACCOUNT record;
            /* NetUser reports policy flags, rather than whether the local credential is empty. */
            accounts.has_password = !NtNovaAccount(NOVA_ACCOUNT_GET, &request, sizeof(request),
                                                    &record, sizeof(record), NULL) && record.HasPassword;
            accounts.have_user = true;
            accounts.manage = admin;
            accounts.current = identity;
            account_row(&view.current, entry, true, admin, accounts.has_password, true);
        } else if (view.count < ARRAYSIZE(accounts.others)) {
            accounts.others[view.count] = identity;
            account_row(&view.others[view.count++], entry, false, admin, false,
                        account_signed_in(identity.rid, sessions, bytes / sizeof(DWORD)));
        }
    }
    NetApiBufferFree(users);
    for (unsigned i = view.count + 1; i < ARRAYSIZE(account_images); ++i)
        images_changed |= account_image_set(i, L"");

    view.admin = accounts.manage;
    view.password = accounts.has_password;
    bool changed = images_changed || previous != accounts.have_user || memcmp(&accounts.view, &view, sizeof(view));
    accounts.view = view;
    return changed;
}

static void account_reset(const char *note)
{
    account_wipe(accounts.input, sizeof(accounts.input));
    accounts.view.page = NOVA_WM_ACCOUNTS_OVERVIEW;
    lstrcpynA(accounts.view.note, note ? note : "", sizeof(accounts.view.note));
    account_read();
    content_scroll = 0;
}

static void account_form(unsigned form, const AccountIdentity *target)
{
    account_wipe(accounts.input, sizeof(accounts.input));
    accounts.view.page = form;
    accounts.view.note[0] = 0;
    accounts.view.user_name[0] = 0;
    memset(accounts.view.dots, 0, sizeof(accounts.view.dots));
    accounts.view.fields = form == NOVA_WM_ACCOUNTS_ADD ? 7 : accounts.has_password ? 7 : 6;
    accounts.view.focus = form == NOVA_WM_ACCOUNTS_PASSWORD && !accounts.has_password ? 1 : 0;
    accounts.view.admin = 0;
    if (target) accounts.target = *target;
    content_scroll = 0;
}

static void account_error(DWORD code)
{
    const char *text = NULL;
    switch (code) {
    case NERR_BadUsername:
        text = "That user name isn't allowed (1-20 characters, none of \" / \\ [ ] : ; | = , + * ? < > @)."; break;
    case NERR_UserExists: text = "There is already an account with that name."; break;
    case NERR_LastAdmin: text = "This is the last administrator: another account has to be one first."; break;
    case NERR_PasswordTooShort: text = "The password is too long."; break;
    case ERROR_ACCESS_DENIED: text = "Access denied. Make sure the other account is signed out."; break;
    case 86:
        text = "The current password is incorrect.";
        account_wipe(accounts.input[0], sizeof(accounts.input[0]));
        accounts.view.dots[0] = 0;
        accounts.view.focus = 0;
        break;
    }
    if (text) lstrcpynA(accounts.view.note, text, sizeof(accounts.view.note));
    else snprintf(accounts.view.note, sizeof(accounts.view.note), "Couldn't change the account (error %lu).", code);
}

static DWORD account_remove(const AccountIdentity *target, bool *removed_profile)
{
    LPWSTR string = NULL;
    if (!account_sid(target->name, &string)) return GetLastError();
    WCHAR registry_path[160];
    swprintf(registry_path, ARRAYSIZE(registry_path),
             L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList\\%ls", string);
    HKEY key;
    LSTATUS profile = RegOpenKeyExW(HKEY_LOCAL_MACHINE, registry_path, 0, KEY_READ, &key);
    if (!profile) RegCloseKey(key);
    DWORD error = NetUserDel(NULL, target->name);
    *removed_profile = !error && (profile == ERROR_FILE_NOT_FOUND || DeleteProfileW(string, NULL, NULL));
    LocalFree(string);
    return error;
}

static void account_submit(HWND window)
{
    unsigned page = accounts.view.page;
    if (page == NOVA_WM_ACCOUNTS_OVERVIEW) return;
    if ((page == NOVA_WM_ACCOUNTS_ADD || page == NOVA_WM_ACCOUNTS_PASSWORD) &&
        wcscmp(accounts.input[1], accounts.input[2])) {
        strcpy(accounts.view.note, "The passwords don't match.");
        accounts.view.focus = 2;
        return;
    }
    DWORD result;
    bool profile = true;
    if (page == NOVA_WM_ACCOUNTS_ADD) {
        USER_INFO_1 user = {
            .usri1_name = accounts.input[0], .usri1_password = accounts.input[1],
            .usri1_priv = accounts.view.admin ? USER_PRIV_ADMIN : USER_PRIV_USER,
            .usri1_flags = UF_NORMAL_ACCOUNT,
        };
        result = NetUserAdd(NULL, 1, (BYTE *)&user, NULL);
    } else if (page == NOVA_WM_ACCOUNTS_PASSWORD) {
        result = NetUserChangePassword(NULL, accounts.current.name, accounts.input[0], accounts.input[1]);
    } else if (page == NOVA_WM_ACCOUNTS_REMOVE) {
        result = account_remove(&accounts.target, &profile);
    } else if (page == NOVA_WM_ACCOUNTS_TYPE) {
        LOCALGROUP_MEMBERS_INFO_3 member = {.lgrmi3_domainandname = accounts.target.name};
        result = accounts.view.admin ?
                 NetLocalGroupAddMembers(NULL, L"Administrators", 3, (BYTE *)&member, 1) :
                 NetLocalGroupDelMembers(NULL, L"Administrators", 3, (BYTE *)&member, 1);
    } else return;

    if (result) {
        account_error(result);
        return;
    }
    if (accounts.elevated_form) {
        accounts.exit_code = profile ? 0 : ACCOUNT_PROFILE_RETAINED;
        DestroyWindow(window);
    } else {
        account_reset(accounts.input[1][0] ? "Your password was changed." : "Your password was removed.");
    }
}

static bool account_launch(HWND window, unsigned action, DWORD rid)
{
    if (accounts.child) return false;
    WCHAR image[MAX_PATH], parameters[64];
    if (!GetModuleFileNameW(NULL, image, ARRAYSIZE(image))) return false;
    if (action == NOVA_WM_ACCOUNTS_ADD) lstrcpyW(parameters, L"--admin-account-add");
    else swprintf(parameters, ARRAYSIZE(parameters), L"%ls %lu",
                  action == NOVA_WM_ACCOUNTS_TYPE ? L"--admin-account-type" : L"--admin-account-remove", rid);
    SHELLEXECUTEINFOW execute = {.cbSize = sizeof(execute), .fMask = SEE_MASK_NOCLOSEPROCESS,
                                .hwnd = window, .lpVerb = L"runas", .lpFile = image, .lpParameters = parameters,
                                .nShow = SW_SHOWNORMAL};
    if (!ShellExecuteExW(&execute) || !execute.hProcess) {
        DWORD error = GetLastError();
        if (error != ERROR_CANCELLED) account_error(error);
        return false;
    }
    accounts.child = execute.hProcess;
    accounts.child_action = action;
    return true;
}

static bool account_begin_admin(unsigned form, DWORD rid)
{
    if (!account_elevated()) return false;
    accounts.elevated_form = true;
    accounts.exit_code = ERROR_CANCELLED;
    if (form == NOVA_WM_ACCOUNTS_ADD) {
        account_form(form, NULL);
        return true;
    }
    for (unsigned i = 0; i < accounts.view.count; ++i) {
        if (accounts.others[i].rid != rid) continue;
        const NovaWmSettingsAccountRow target = accounts.view.others[i];
        account_form(form, &accounts.others[i]);
        accounts.view.current = target;
        if (form == NOVA_WM_ACCOUNTS_TYPE) {
            accounts.view.admin = account_admin(accounts.target.name);
            snprintf(accounts.view.current.name, sizeof(accounts.view.current.name),
                     "Change account type: %s", target.name);
        } else {
            NOVA_ACCOUNT_REQUEST request = {.Rid = rid};
            NOVA_ACCOUNT identity;
            bool have_profile = !NtNovaAccount(NOVA_ACCOUNT_GET, &request, sizeof(request), &identity, sizeof(identity), NULL)
                                && identity.Profile[0];
            snprintf(accounts.view.current.name, sizeof(accounts.view.current.name), "Delete account and data? (%s)", target.name);
            snprintf(accounts.view.explanation, sizeof(accounts.view.explanation),
                     "Deleting %s's account removes their files from this PC: %s.", target.name,
                     have_profile ? identity.Profile : "C:\\Users\\...");
        }
        return true;
    }
    return false;
}

static bool account_tick(void)
{
    if (accounts.child && WaitForSingleObject(accounts.child, 0) == WAIT_OBJECT_0) {
        DWORD code;
        bool got = GetExitCodeProcess(accounts.child, &code);
        CloseHandle(accounts.child);
        accounts.child = NULL;
        if (got && !code) account_reset(accounts.child_action == NOVA_WM_ACCOUNTS_ADD ? "The account was added." :
                                        accounts.child_action == NOVA_WM_ACCOUNTS_TYPE ? "The account type was changed." :
                                        "The account and its files were removed.");
        else if (got && code == ACCOUNT_PROFILE_RETAINED) account_reset("The account was removed; its profile could not be deleted.");
        else account_read();
        return true;
    }
    return accounts.view.page == NOVA_WM_ACCOUNTS_OVERVIEW && account_read();
}

static void account_leave(void)
{
    account_wipe(accounts.input, sizeof(accounts.input));
    account_images_clear();
    accounts.view.page = NOVA_WM_ACCOUNTS_OVERVIEW;
}

static void account_close(void)
{
    account_leave();
    if (accounts.child) CloseHandle(accounts.child);
}

static void account_hit(void *context, GdiRect box, enum SettingsAccountAction action, unsigned index)
{
    (void)context;
    if (accounts.hit_count < ARRAYSIZE(accounts.hits))
        accounts.hits[accounts.hit_count++] = (AccountHit){box, action, index};
}

static void account_paint(int x, int y, int width)
{
    accounts.hit_count = 0;
    if (!accounts.have_user) {
        GdiTextT(x, y, "The account signed in could not be read; sign out and in again.", UI_TEXT2);
        return;
    }
    SettingsAccountsBody(&accounts.view, x, y, width, true, account_hit, NULL, NULL, 0);
}

static void account_cancel(HWND window)
{
    if (accounts.elevated_form) DestroyWindow(window);
    else account_reset(NULL);
}

static void account_picture_open(void)
{
    WCHAR selected[MAX_PATH];
    account_picture_path(accounts.current.name, selected);
    account_images_clear();
    accounts.view.page = NOVA_WM_ACCOUNTS_PICTURES;
    accounts.view.count = 0;
    accounts.view.picture_selection = selected[0] ? UINT32_MAX : 0;
    content_scroll = 0;

    WIN32_FIND_DATAW file;
    HANDLE find = FindFirstFileW(SETTINGS_WALLPAPER_DIR L"*.png", &file);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        size_t chars = wcslen(file.cFileName);
        if ((file.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || chars <= 4 ||
            _wcsicmp(file.cFileName + chars - 4, L".png") ||
            chars + ARRAYSIZE(SETTINGS_WALLPAPER_DIR) > MAX_PATH) continue;
        unsigned slot = accounts.view.count++;
        while (slot && wcscmp(picture_basename(account_images[slot - 1].path), file.cFileName) > 0) {
            account_images[slot] = account_images[slot - 1];
            --slot;
        }
        lstrcpyW(account_images[slot].path, SETTINGS_WALLPAPER_DIR);
        lstrcatW(account_images[slot].path, file.cFileName);
    } while (accounts.view.count < ARRAYSIZE(account_images) && FindNextFileW(find, &file));
    FindClose(find);
    for (unsigned i = 0; selected[0] && i < accounts.view.count; ++i) {
        if (_wcsicmp(selected, account_images[i].path)) continue;
        accounts.view.picture_selection = i + 1;
        break;
    }
}

static void account_picture_apply(HWND window, LPCWSTR name)
{
    NOVA_ACCOUNT_PICTURE_REQUEST request = {0};
    bool have_picture = name[0] != 0;
    if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, request.FileName, sizeof(request.FileName), NULL, NULL) ||
        NtNovaAccount(NOVA_ACCOUNT_SET_OWN_PICTURE, &request, sizeof(request), NULL, 0, NULL)) {
        MessageBoxW(window, L"The account picture could not be changed.", L"Accounts", MB_OK | MB_ICONWARNING);
        return;
    }
    account_images_clear();
    OutputDebugStringA(have_picture ? "[SETTINGS] Account picture changed\n" : "[SETTINGS] Account picture removed\n");
    account_reset(have_picture ? "Your picture was changed." : "Your picture was removed.");
}

static void account_click(HWND window, int x, int y)
{
    for (unsigned i = 0; i < accounts.hit_count; ++i) {
        AccountHit hit = accounts.hits[i];
        if (!inside(hit.rect, x, y)) continue;
        switch (hit.action) {
        case SETTINGS_ACCOUNT_ADD: account_launch(window, NOVA_WM_ACCOUNTS_ADD, 0); break;
        case SETTINGS_ACCOUNT_PASSWORD: account_form(NOVA_WM_ACCOUNTS_PASSWORD, &accounts.current); break;
        case SETTINGS_ACCOUNT_TYPE:
        case SETTINGS_ACCOUNT_REMOVE:
            if (hit.index && hit.index <= accounts.view.count)
                account_launch(window, hit.action == SETTINGS_ACCOUNT_TYPE ? NOVA_WM_ACCOUNTS_TYPE : NOVA_WM_ACCOUNTS_REMOVE,
                               accounts.others[hit.index - 1].rid);
            break;
        case SETTINGS_ACCOUNT_FIELD: accounts.view.focus = hit.index; break;
        case SETTINGS_ACCOUNT_CHIP: accounts.view.admin = hit.index; break;
        case SETTINGS_ACCOUNT_OK: account_submit(window); break;
        case SETTINGS_ACCOUNT_CANCEL: account_cancel(window); break;
        case SETTINGS_ACCOUNT_PICTURE: account_picture_open(); break;
        case SETTINGS_ACCOUNT_PICTURE_NONE: account_picture_apply(window, L""); break;
        case SETTINGS_ACCOUNT_PICTURE_CHOICE:
            if (hit.index < accounts.view.count)
                account_picture_apply(window, picture_basename(account_images[hit.index].path));
            break;
        default: break;
        }
        break;
    }
}

static bool account_key(HWND window, WPARAM key)
{
    unsigned page = accounts.view.page;
    if (page == NOVA_WM_ACCOUNTS_OVERVIEW) return false;
    if (key == VK_ESCAPE) account_cancel(window);
    else if (key == VK_RETURN) account_submit(window);
    else if ((page == NOVA_WM_ACCOUNTS_ADD || page == NOVA_WM_ACCOUNTS_PASSWORD) &&
             (key == VK_TAB || key == VK_UP || key == VK_DOWN)) {
        bool reverse = key == VK_UP || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0);
        do accounts.view.focus = (accounts.view.focus + (reverse ? 2 : 1)) % 3;
        while (!(accounts.view.fields & (1u << accounts.view.focus)));
    } else return false;
    return true;
}

static bool account_char(WPARAM key)
{
    unsigned page = accounts.view.page, field = accounts.view.focus;
    if (page != NOVA_WM_ACCOUNTS_ADD && page != NOVA_WM_ACCOUNTS_PASSWORD) return false;
    bool name = page == NOVA_WM_ACCOUNTS_ADD && field == 0;
    WCHAR *input = accounts.input[field];
    size_t length = wcslen(input), capacity = name ? 20 : ARRAYSIZE(accounts.input[field]) - 1;
    if (key == '\b' && length) input[--length] = 0;
    else if (key >= 32 && key <= 126 && length < capacity) {
        input[length++] = (WCHAR)key;
        input[length] = 0;
    } else return false;
    if (name) {
        for (size_t i = 0; i < length; ++i) accounts.view.user_name[i] = (char)input[i];
        accounts.view.user_name[length] = 0;
    } else accounts.view.dots[field] = length > NOVA_WM_SETTINGS_PASSWORD_DOTS ?
                                       NOVA_WM_SETTINGS_PASSWORD_DOTS : (unsigned)length;
    return true;
}
