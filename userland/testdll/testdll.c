/* testdll.dll — exercises DllMain, exported functions and static TLS */
#define NOVA_BUILD_TESTDLL
#include <windows.h>

__declspec(dllexport) volatile LONG g_process_attach, g_process_detach;
__declspec(dllexport) volatile LONG g_thread_attach, g_thread_detach;

/* Static (implicit) TLS: each thread gets its own copy */
static __declspec(thread) int t_value = 0xABCD;

/* dlltest's other child: how the program's end finds its other threads */
static volatile LONG g_beats;
static HANDLE g_beater;
static CRITICAL_SECTION g_held;
static BOOL g_wait_for_it;

static DWORD WINAPI beat(LPVOID arg)
{
    (void)arg;
    EnterCriticalSection(&g_held);
    for (;;) InterlockedIncrement(&g_beats);
}

/* A thread that runs on, holding a lock, until the program ends; then
 * DllMain ends it with 42 if that thread has stopped by then, else 43, or
 * (@wait) waits for the lock, which nobody can release */
__declspec(dllexport) void testdll_watch_end(BOOL wait)
{
    InitializeCriticalSection(&g_held);
    g_wait_for_it = wait;
    g_beater = CreateThread(0, 0, beat, 0, 0, 0);
    while (!g_beats) Sleep(1);
}

static void ending(void)
{
    LONG beats = g_beats;
    if (!g_beater) return;
    if (g_wait_for_it) {
        EnterCriticalSection(&g_held);
        TerminateProcess(GetCurrentProcess(), 44);
    }
    BOOL ended = WaitForSingleObject(g_beater, 0) == WAIT_OBJECT_0;
    Sleep(50);
    TerminateProcess(GetCurrentProcess(), ended && g_beats == beats ? 42 : 43);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)inst; (void)reserved;
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        /* dlltest's child: refuse to load, so the process must not start */
        if (GetEnvironmentVariableA("NOVA_TESTDLL_REFUSE", 0, 0)) return FALSE;
        InterlockedIncrement(&g_process_attach);
        break;
    case DLL_PROCESS_DETACH: InterlockedIncrement(&g_process_detach); ending(); break;
    case DLL_THREAD_ATTACH:  InterlockedIncrement(&g_thread_attach);  break;
    case DLL_THREAD_DETACH:  InterlockedIncrement(&g_thread_detach);  break;
    }
    return TRUE;
}

__declspec(dllexport) int testdll_add(int a, int b) { return a + b; }
__declspec(dllexport) int testdll_get_tls(void) { return t_value; }
__declspec(dllexport) void testdll_set_tls(int v) { t_value = v; }
__declspec(dllexport) LONG testdll_process_attach(void) { return g_process_attach; }
__declspec(dllexport) LONG testdll_thread_attach(void) { return g_thread_attach; }
