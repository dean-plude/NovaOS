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
 */
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "novastore/ask.h"

#define OPEN_ID 0x4E55494Fu                 /* novaui's WmActivateOpenWith */

static StoreAsk g_ask = { .magic = STORE_ASK_MAGIC };

static HWND window(void)
{
    WCHAR t[] = L"" STORE_TITLE;
    return FindWindowW(L"NovaUI", t);
}

static HWND start(bool quiet)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    WCHAR cmd[] = L"novastore.exe /quiet", exe[MAX_PATH];
    HWND h = NULL;
    GetSystemDirectoryW(exe, MAX_PATH);
    lstrcatW(exe, L"\\novastore.exe");
    if (!quiet) cmd[13] = 0;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return NULL;
    while (!(h = window()) && WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT) {}
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return h;
}

int main(int argc, char **argv)
{
    static const char *const alone[] = { "open", "close", "refresh", "updates", "update" };
    static const char *const named[] = { "install", "update", "remove" };
    bool ok = false;
    for (int i = 0; i < 5; i++) ok |= argc == 2 && !_stricmp(argv[1], alone[i]);
    for (int i = 0; i < 3; i++) ok |= argc > 2 && !_stricmp(argv[1], named[i]);
    if (!ok) {
        printf("Usage: store install|update|remove <program name> | store update | store open | store refresh | store updates | store close\n");
        return 1;
    }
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
    /* (it answers only a program with at least its own rights) */
    const char volatile *a = g_ask.answer;
    if (!*a) { printf("The App Store was opened by an administrator: run this with sudo.\n"); return 1; }
    printf("%s\n", g_ask.answer);
    return 0;
}
