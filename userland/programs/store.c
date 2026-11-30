/* Compatibility command for the native App Store and novaos winget source. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "store_command.h"

__declspec(dllimport) LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR command, int *count);
__declspec(dllimport) BOOL WINAPI QueryFullProcessImageNameW(HANDLE process, DWORD flags, LPWSTR name, PDWORD length);

#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#define SYSTEM32 L"C:\\Windows\\System32\\"
#define SYSWOW64 L"C:\\Windows\\SysWOW64\\"
#ifdef _WIN64
#define NATIVE_SYSTEM SYSTEM32
#else
#define NATIVE_SYSTEM L"C:\\Windows\\Sysnative\\"
#endif

static BOOL CALLBACK find_store(HWND window, LPARAM parameter)
{
    DWORD pid;
    if (!GetWindowThreadProcessId(window, &pid)) return TRUE;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return TRUE;
    WCHAR image[MAX_PATH];
    DWORD length = ARRAYSIZE(image);
    BOOL known = QueryFullProcessImageNameW(process, 0, image, &length);
    CloseHandle(process);
    if (!known || (_wcsicmp(image, SYSTEM32 L"appstore.exe") &&
                   _wcsicmp(image, SYSWOW64 L"appstore.exe") &&
                   _wcsicmp(image, NATIVE_SYSTEM L"appstore.exe"))) return TRUE;

    WCHAR class_name[32];
    if (!GetClassNameW(window, class_name, ARRAYSIZE(class_name)) ||
        wcscmp(class_name, STORE_WINDOW_CLASS)) return TRUE;
    *(HWND *)parameter = window;
    return FALSE;
}

static HWND store_window(void)
{
    HWND window = NULL;
    EnumWindows(find_store, (LPARAM)&window);
    return window;
}

static BOOL start_store(LPCWSTR mode)
{
    WCHAR command[48] = L"appstore.exe";
    wcscat(command, mode);

    STARTUPINFOW startup = { .cb = sizeof(startup) };
    PROCESS_INFORMATION child;
    if (!CreateProcessW(NATIVE_SYSTEM L"appstore.exe", command, NULL, NULL, FALSE, 0, NULL, NULL,
                        &startup, &child)) return FALSE;
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return TRUE;
}

static int control_store(enum StoreCommand action)
{
    HWND window = store_window();
    if (window) {
        DWORD_PTR result;
        if (!SendMessageTimeoutW(window, action == STORE_CLOSE ? WM_CLOSE : STORE_WM_COMMAND, action, 0,
                                 SMTO_ABORTIFHUNG, 2000, &result) || (action != STORE_CLOSE && !result)) {
            fputs("The App Store did not accept the command.\n", stderr);
            return 1;
        }
    } else if (action == STORE_CLOSE) {
        puts("The App Store is not open.");
        return 0;
    } else if (!start_store(action == STORE_REFRESH ? L" --refresh" : action == STORE_UPDATES ? L" --updates" : L"")) {
        fputs("Could not open the App Store.\n", stderr);
        return 1;
    }

    if (action == STORE_REFRESH) puts("Catalog refresh requested.");
    else if (action == STORE_UPDATES) puts("Opened the App Store's updates.");
    else if (action == STORE_OPEN) puts("Opened the App Store.");
    else puts("Closed the App Store.");
    return 0;
}

static int install_store(int count, WCHAR **args)
{
    size_t length = 0;
    for (int i = 0; i < count; ++i)
        length += wcslen(args[i]) + (i != 0);
    if (length == 0 || length >= 32767) {
        fputs("Specify a valid App Store package name.\n", stderr);
        return 1;
    }

    WCHAR *name = malloc((length + 1) * sizeof(*name));
    if (!name) return 1;
    WCHAR *out = name;
    for (int i = 0; i < count; ++i) {
        if (i) *out++ = L' ';
        size_t chars = wcslen(args[i]);
        memcpy(out, args[i], chars * sizeof(*out));
        out += chars;
    }
    *out = 0;

    static const WCHAR prefix[] = L"winget.exe install --source novaos --exact --name ";
    WCHAR *command = malloc((ARRAYSIZE(prefix) + 2 * length + 2) * sizeof(*command));
    if (!command) {
        free(name);
        return 1;
    }
    memcpy(command, prefix, sizeof(prefix));
    out = command + ARRAYSIZE(prefix) - 1;
    *out++ = L'"';
    /* Preserve literal quotes and preceding backslashes as one winget argument. */
    for (WCHAR *arg = name; *arg;) {
        size_t slashes = 0;
        while (*arg == L'\\') {
            ++slashes;
            ++arg;
        }
        if (!*arg || *arg == L'"') slashes *= 2;
        if (*arg == L'"') ++slashes;
        while (slashes) {
            *out++ = L'\\';
            --slashes;
        }
        if (*arg) *out++ = *arg++;
    }
    *out++ = L'"';
    *out = 0;
    free(name);

    if (!store_window()) start_store(L" --background");  /* Keep the console active during installation. */
    STARTUPINFOW startup = {
        .cb = sizeof(startup),
        .dwFlags = STARTF_USESTDHANDLES,
        .hStdInput = GetStdHandle(STD_INPUT_HANDLE),
        .hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE),
        .hStdError = GetStdHandle(STD_ERROR_HANDLE),
    };
    PROCESS_INFORMATION child;
    BOOL started = CreateProcessW(NATIVE_SYSTEM L"winget.exe", command, NULL, NULL, FALSE, 0, NULL,
                                  NULL, &startup, &child);
    free(command);
    if (!started) {
        fputs("Could not start winget.\n", stderr);
        return 1;
    }
    CloseHandle(child.hThread);
    DWORD code = 1;
    if (WaitForSingleObject(child.hProcess, INFINITE) == WAIT_OBJECT_0)
        GetExitCodeProcess(child.hProcess, &code);
    CloseHandle(child.hProcess);
    return (int)code;
}

int main(void)
{
    int count;
    WCHAR **args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return 1;
    int result;
    if (count > 2 && !_wcsicmp(args[1], L"install")) result = install_store(count - 2, args + 2);
    else if (count == 2 && !_wcsicmp(args[1], L"open")) result = control_store(STORE_OPEN);
    else if (count == 2 && !_wcsicmp(args[1], L"close")) result = control_store(STORE_CLOSE);
    else if (count == 2 && !_wcsicmp(args[1], L"updates")) result = control_store(STORE_UPDATES);
    else if (count == 2 && !_wcsicmp(args[1], L"refresh")) result = control_store(STORE_REFRESH);
    else {
        fputs("Usage: store install <program name> | store open | store refresh | store updates | store close\n", stderr);
        result = 1;
    }
    LocalFree(args);
    return result;
}
