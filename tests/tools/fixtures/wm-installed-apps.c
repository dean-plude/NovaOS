#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

#define FULL L"NovaOS.PackageTest_1.0.0.0_x64__rtg2wbn51qgvw"
#define USER_KEY L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages\\" FULL
#define MACHINE_KEY L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AppModel\\PackageRepository\\Packages\\" FULL

static LSTATUS package_status(HKEY root, LPCWSTR key)
{
    HKEY open;
    LSTATUS status = RegOpenKeyExW(root, key, 0, KEY_READ | KEY_WOW64_64KEY, &open);
    if (status == ERROR_SUCCESS) RegCloseKey(open);
    return status;
}

static HANDLE shell_run(LPCWSTR verb, LPCWSTR file, LPCWSTR args)
{
    SHELLEXECUTEINFOW request = {
        .cbSize = sizeof(request), .fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI,
        .lpVerb = verb, .lpFile = file, .lpParameters = args, .nShow = SW_SHOWNORMAL,
    };
    if (!ShellExecuteExW(&request)) return NULL;
    return request.hProcess;
}

static DWORD exit_status(HANDLE process, DWORD wait)
{
    DWORD status = ERROR_GEN_FAILURE;
    if (process && WaitForSingleObject(process, wait) == WAIT_OBJECT_0)
        GetExitCodeProcess(process, &status);
    if (process) CloseHandle(process);
    return status;
}

static BOOL packaged_start_logged(void)
{
    static const char expected[] = "appxtest: started as NovaOS.PackageTest_rtg2wbn51qgvw!App";
    for (unsigned attempt = 0; attempt < 200; ++attempt) {
        HANDLE log = CreateFileW(L"C:\\Temp\\appxtest-start.log", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 NULL, OPEN_EXISTING, 0, NULL);
        if (log != INVALID_HANDLE_VALUE) {
            char text[256] = {0};
            DWORD bytes;
            BOOL read = ReadFile(log, text, sizeof(text) - 1, &bytes, NULL);
            CloseHandle(log);
            if (read && strstr(text, expected)) return TRUE;
        }
        Sleep(250);
    }
    return FALSE;
}

int main(void)
{
    OutputDebugStringA("wm-installed-apps: requesting package installation\n");
#ifdef _WIN64
    static const WCHAR appx[] = L"C:\\Windows\\System32\\appx.exe";
#else
    static const WCHAR appx[] = L"C:\\Windows\\Sysnative\\appx.exe";
#endif
    HANDLE install = shell_run(L"runas", appx, L"install C:\\Tests\\Appx\\PackageTest.msix -AllowUnsigned");
    DWORD status = exit_status(install, 90000);
    if (status || package_status(HKEY_CURRENT_USER, USER_KEY) != ERROR_SUCCESS ||
        package_status(HKEY_LOCAL_MACHINE, MACHINE_KEY) != ERROR_SUCCESS) {
        char message[100];
        snprintf(message, sizeof(message), "wm-installed-apps: install failed status %lu\n",
                 (unsigned long)status);
        OutputDebugStringA(message);
        return 1;
    }
    OutputDebugStringA("wm-installed-apps: registered for current user\n");
    if (!packaged_start_logged()) return 6;
    OutputDebugStringA("wm-installed-apps: PASS packaged Start activation\n");
#ifdef _WIN64
    HANDLE settings = shell_run(L"open", L"ms-settings:appsfeatures", NULL);
#else
    HANDLE settings = shell_run(L"open", L"C:\\Windows\\SysWOW64\\settings.exe", L"ms-settings:appsfeatures");
#endif
    if (!settings) return 2;
    BOOL probe_wow, settings_wow;
    if (!IsWow64Process(GetCurrentProcess(), &probe_wow) || !IsWow64Process(settings, &settings_wow) ||
        probe_wow != settings_wow) {
        CloseHandle(settings);
        OutputDebugStringA("wm-installed-apps: Settings machine differs from fixture\n");
        return 3;
    }
    if (exit_status(settings, 120000)) return 4;
    status = package_status(HKEY_CURRENT_USER, USER_KEY);
    if (status != ERROR_FILE_NOT_FOUND && status != ERROR_PATH_NOT_FOUND) return 5;
    OutputDebugStringA("wm-installed-apps: PASS current-user package unregistered\n");
    return 0;
}
