/*
 * store.exe — the App Store from the command line
 *
 *   store install|update|remove NAME   get, update or remove a program
 *   store update                       list the programs with a newer version
 *   store open | close | refresh | updates
 *
 * It passes the command to the App Store's window (novastore.exe; opened
 * behind the active window when there is none, which keeps the keyboard)
 * and prints what the App Store says: novastore/ask.h.  What becomes of an
 * install is the App Store's to say, in its window and as "[STORE] NAME:
 * ..." in the debug log.
 *
 * An administrator's App Store installs with that account's full rights, so
 * for the commands that change programs UAC asks here first, as it does for
 * Windows' winget.  A standard user's asks for an administrator itself.
 */
#include <windows.h>
#include <winternl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "novastore/ask.h"

#define OPEN_ID 0x4E55494Fu                 /* novaui's WmActivateOpenWith */
#define CTL_SHELL_OPEN 66                   /* kernel/um/um_gui.c: 1,024 bytes with what to open */

static StoreAsk g_ask = { .magic = STORE_ASK_MAGIC };

static HWND window(void)
{
    WCHAR t[] = L"" STORE_TITLE;
    return FindWindowW(L"NovaUI", t);
}

/* The desktop opens it, with the rights it gives the App Store */
static HWND start(bool quiet)
{
    char what[1024] = "nova-app:store /quiet";
    HWND h = NULL;
    if (!quiet) what[14] = 0;
    if (!NtNovaGuiCtl(0, CTL_SHELL_OPEN, 0, what)) return NULL;
    for (int tries = 0; !(h = window()) && tries < 300; tries++) Sleep(100);
    return h;
}

/* This is an administrator's program with a standard user's rights (UAC) */
static bool limited(void)
{
    HANDLE t;
    DWORD n, type = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
    if (!GetTokenInformation(t, TokenElevationType, &type, sizeof(type), &n)) type = 0;
    CloseHandle(t);
    return type == 3;                       /* TokenElevationTypeLimited */
}

/* The same command as administrator once UAC's prompt agrees, on this console */
static int as_administrator(void)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    WCHAR exe[MAX_PATH];
    DWORD code = 1;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH) ||
        !CreateProcessW(exe, GetCommandLineW(), NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &si, &pi)) {
        printf("Could not ask for an administrator's rights.\n");
        return 1;
    }
    if (NT_SUCCESS(NtNovaAccount(NOVA_ACCOUNT_ELEVATE, pi.hProcess, 0, 0, 0, 0))) {
        ResumeThread(pi.hThread);
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &code);
    } else {
        TerminateProcess(pi.hProcess, 1);
        printf("The operation was canceled by the user.\n");
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

int main(int argc, char **argv)
{
    static const char *const alone[] = { "open", "close", "refresh", "updates", "update" };
    static const char *const named[] = { "install", "update", "remove" };
    bool ok = false, change = false;
    for (int i = 0; i < 5; i++) ok |= argc == 2 && !_stricmp(argv[1], alone[i]);
    for (int i = 0; i < 3; i++) change |= argc > 2 && !_stricmp(argv[1], named[i]);
    if (!ok && !change) {
        printf("Usage: store install|update|remove <program name> | store update | store open | store refresh | store updates | store close\n");
        return 1;
    }
    if (change && limited()) return as_administrator();
    for (int i = 1; i < argc; i++) {        /* "store install Mesa 3D" */
        size_t n = strlen(g_ask.cmd);
        snprintf(g_ask.cmd + n, sizeof(g_ask.cmd) - n, "%s%s", i > 1 ? " " : "", argv[i]);
    }
    CharLowerBuffA(g_ask.cmd, (DWORD)strlen(argv[1]));
    bool front = !strcmp(g_ask.cmd, "open") || !strcmp(g_ask.cmd, "updates");
    HWND h = window();
    if (!h && !strcmp(g_ask.cmd, "close")) { printf("The App Store is not open.\n"); return 0; }
    if (h && front) {
        if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
        SetForegroundWindow(h);
    }
    if (!h) h = start(!front);
    if (!h) { printf("Could not open the App Store.\n"); return 1; }
    char text[64];
    snprintf(text, sizeof(text), "?%lu %llx", (unsigned long)GetCurrentProcessId(), (unsigned long long)(ULONG_PTR)&g_ask);
    COPYDATASTRUCT d = { OPEN_ID, (DWORD)strlen(text), text };
    DWORD_PTR r = 0;
    for (int tries = 0; !r; tries++) {      /* (0: it was still opening its window) */
        if (tries == 50 || !SendMessageTimeoutW(h, WM_COPYDATA, 0, (LPARAM)&d, SMTO_ABORTIFHUNG, 60000, &r)) {
            printf("The App Store does not answer.\n");
            return 1;
        }
        if (!r) Sleep(100);
    }
    /* (an administrator's changes programs only for one with its own rights) */
    const char volatile *a = g_ask.answer;
    if (!*a) { printf("The App Store was opened by an administrator: run this with sudo.\n"); return 1; }
    printf("%s\n", g_ask.answer);
    return 0;
}
