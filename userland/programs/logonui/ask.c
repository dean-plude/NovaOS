/* ask.c — logonui.exe and the kernel (ask.h) */
#include <windows.h>
#include <winternl.h>
#include <novasys.h>
#include <string.h>
#include "ask.h"

void UiNews(void);                          /* novaui.h's, which does not go with windows.h */

static CRITICAL_SECTION g_lock;
static NovaLogon g_now;

void Wipe(void *p, unsigned long long n) { SecureZeroMemory(p, (SIZE_T)n); }

static DWORD WINAPI hear(LPVOID arg)
{
    static NovaLogon q;
    (void)arg;
    while (q.op = LOGON_WAIT, NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_LOGON, &q)) {
        EnterCriticalSection(&g_lock);
        g_now = q;
        LeaveCriticalSection(&g_lock);
        UiNews();
    }
    ExitProcess(1);                         /* (not the logonui.exe that the desktop started) */
}

int AskStart(void)
{
    InitializeCriticalSection(&g_lock);
    HANDLE t = CreateThread(NULL, 0, hear, NULL, 0, NULL);
    if (t) CloseHandle(t);
    return t != NULL;
}

void AskNow(NovaLogon *out)
{
    EnterCriticalSection(&g_lock);
    *out = g_now;
    LeaveCriticalSection(&g_lock);
}

void AskTell(NovaLogon *q)
{
    NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_LOGON, q);
    Wipe(q, sizeof(*q));
}
