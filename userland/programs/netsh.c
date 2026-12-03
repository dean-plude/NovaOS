/* Netsh command host. Firewall policy is supplied by the Win32 firewall COM API. */
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>

#include "netsh/advfirewall.h"

__declspec(dllimport) LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR command, int *count);

static BOOL token_elevation(BOOL *elevated)
{
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return FALSE;
    TOKEN_ELEVATION elevation;
    DWORD size;
    BOOL ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
    CloseHandle(token);
    if (ok) *elevated = elevation.TokenIsElevated != 0;
    return ok;
}

static int elevate_command(void)
{
    WCHAR path[MAX_PATH];
    DWORD size = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (!size || size >= MAX_PATH) return 1;
    const WCHAR *tail = GetCommandLineW();
    while (*tail == L' ' || *tail == L'\t') ++tail;
    if (*tail == L'"') {
        while (*++tail && *tail != L'"') {}
        if (*tail) ++tail;
    } else {
        while (*tail && *tail != L' ' && *tail != L'\t') ++tail;
    }
    while (*tail == L' ' || *tail == L'\t') ++tail;

    SHELLEXECUTEINFOW run = {
        .cbSize = sizeof(run),
        .fMask = SEE_MASK_NOCLOSEPROCESS,
        .lpVerb = L"runas",
        .lpFile = path,
        .lpParameters = tail,
        .nShow = SW_SHOWNORMAL,
    };
    if (!ShellExecuteExW(&run)) {
        DWORD error = GetLastError();
        fprintf(stderr, "The firewall command could not be elevated (error %lu).\n", (unsigned long)error);
        return (int)error;
    }
    DWORD status = 1;
    if (WaitForSingleObject(run.hProcess, INFINITE) == WAIT_OBJECT_0)
        GetExitCodeProcess(run.hProcess, &status);
    CloseHandle(run.hProcess);
    return (int)status;
}

int main(void)
{
    int count;
    LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return 1;
    int status = 1;
    if (count < 2 || lstrcmpiW(args[1], L"advfirewall")) {
        fputs("Usage: netsh advfirewall <command>\n", stderr);
    } else if (NetshFirewallWrites(count - 2, args + 2)) {
        BOOL elevated;
        if (token_elevation(&elevated))
            status = elevated ? NetshFirewall(count - 2, args + 2) : elevate_command();
        else fputs("The current firewall token could not be queried.\n", stderr);
    } else {
        status = NetshFirewall(count - 2, args + 2);
    }
    LocalFree(args);
    return status;
}
