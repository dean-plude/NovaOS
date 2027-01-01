/*
 * asksetup.c — SetupAsk: setuphost.exe's pipe, from a program that shows
 * what it does (novasetup.h)
 */
#include <windows.h>
#include <novasetup.h>
#include <stdio.h>
#include <string.h>

#define START_MS 15000                      /* until it answers, just started */

static bool elevated(void)
{
    TOKEN_ELEVATION e = { 0 };
    DWORD n;
    HANDLE t;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
    bool ok = GetTokenInformation(t, TokenElevation, &e, sizeof(e), &n) && e.TokenIsElevated;
    CloseHandle(t);
    return ok;
}

static bool start_host(void)
{
    char path[MAX_PATH], line[MAX_PATH + 2];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    UINT n = GetSystemDirectoryA(path, MAX_PATH - 20);
    snprintf(path + n, sizeof(path) - n, "\\setuphost.exe");
    snprintf(line, sizeof(line), "\"%s\"", path);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(path, line, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool SetupAsk(const SetupQuestion *q, SetupAnswer *a)
{
    DWORD got = 0;
    bool started = false;
    const char *why = "Setup needs an administrator.";
    bool admin = elevated();
    if (admin) {
        why = "Setup's program (setuphost.exe) does not answer.";
        ULONGLONG end = GetTickCount64() + START_MS;
        for (;;) {
            if (CallNamedPipeA(SETUP_PIPE, (void *)q, sizeof(*q), a, sizeof(*a), &got, 1000) && got == sizeof(*a)) return true;
            if (GetLastError() == ERROR_FILE_NOT_FOUND && !started) {
                /* (how an installation goes is asked of the one that runs it, not of a new one) */
                if (q->what == SETUP_ASK_STATUS || !start_host()) break;
                started = true;
            }
            if (GetTickCount64() >= end) break;
            Sleep(50);
        }
    }
    memset(a, 0, sizeof(*a));
    a->ok = admin ? 0 : -1;
    a->status.state = SETUP_FAILED;
    snprintf(a->status.error, sizeof(a->status.error), "%s", why);
    return false;
}
