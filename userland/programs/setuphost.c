/*
 * setuphost.exe — installing NovaOS on a disk
 *
 * What Windows' SetupHost.exe is to its Setup: the work behind the
 * installer's window (novasetup.exe) and `install` in the Terminal, which
 * start it and ask it over a pipe (novasetup.h).  It lists the disks
 * (setuphost/list.c) and installs on one (install.c) through
 * \\.\PhysicalDriveN, with the kernel's own FAT, NTFS and partition code
 * built in (kernel/fs/): the kernel itself does not install anything.
 * It goes on when the window closes, and ends half a minute after the last
 * question when it is not installing.
 *
 * It runs as whoever started it, who must be an administrator, and answers
 * administrators only.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "setuphost/host.h"

#define IDLE_MS 30000

static CRITICAL_SECTION g_work;             /* the disks: listing them, or installing */
static volatile LONGLONG g_asked;           /* when the last question was answered (GetTickCount64) */
static volatile LONG g_answering;           /* questions being answered */
static SetupDisk g_list[SETUP_MAX_DISKS];   /* the last list, for who asks while it installs */
static int g_listed;

static bool installing(void)
{
    SetupStatus st;
    SetupGetStatus(&st);
    return st.state == SETUP_RUNNING;
}

static DWORD WINAPI worker(LPVOID arg)
{
    (void)arg;
    EnterCriticalSection(&g_work);
    SetupRun();
    LeaveCriticalSection(&g_work);
    InterlockedExchange64(&g_asked, (LONGLONG)GetTickCount64());
    return 0;
}

static int start(const SetupQuestion *q)
{
    if (installing()) return 0;
    EnterCriticalSection(&g_work);
    bool ok = SetupPrepare(q);
    LeaveCriticalSection(&g_work);
    if (!ok) return 0;
    HANDLE t = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (t) CloseHandle(t);
    else worker(NULL);                      /* (here, then: the one that asked waits) */
    return 1;
}

static void list(void)
{
    if (installing()) return;
    EnterCriticalSection(&g_work);
    g_listed = SetupListDisks(g_list, SETUP_MAX_DISKS);
    LeaveCriticalSection(&g_work);
}

/* The program at the other end is an administrator's */
static bool may_ask(HANDLE pipe)
{
    ULONG pid = 0;
    TOKEN_ELEVATION e = { 0 };
    DWORD n;
    HANDLE t = NULL, p = GetNamedPipeClientProcessId(pipe, &pid) ? OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pid) : NULL;
    bool ok = p && OpenProcessToken(p, TOKEN_QUERY, &t) && GetTokenInformation(t, TokenElevation, &e, sizeof(e), &n) &&
              e.TokenIsElevated;
    if (t) CloseHandle(t);
    if (p) CloseHandle(p);
    return ok;
}

static void answer(HANDLE pipe, SetupQuestion *q, SetupAnswer *a)
{
    DWORD n = 0;
    for (int i = 0; i < 100 && PeekNamedPipe(pipe, NULL, 0, NULL, &n, NULL) && !n; i++) Sleep(10);   /* (one that says nothing: a second) */
    if (!n || !ReadFile(pipe, q, sizeof(*q), &n, NULL) || n != sizeof(*q) || !may_ask(pipe)) return;
    InterlockedIncrement(&g_answering);
    memset(a, 0, sizeof(*a));
    SetupMedia m;
    switch (q->what) {
    case SETUP_ASK_INFO:
        a->ok = HostMedia(&m);
        a->info.live = m.live != 0;
        snprintf(a->info.media, sizeof(a->info.media), "%s", m.media);
        a->info.c_saved = m.c_saved != 0;
        a->info.vmd = m.vmd != 0;
        a->info.beside_bytes = SetupBesideBytes();
        break;
    case SETUP_ASK_DISKS:
        list();
        a->ok = g_listed;
        memcpy(a->disk, g_list, sizeof(g_list));
        break;
    case SETUP_ASK_START:
        q->disk.name[sizeof(q->disk.name) - 1] = q->disk.model[sizeof(q->disk.model) - 1] = 0;
        a->ok = start(q);
        break;
    }
    SetupGetStatus(&a->status);
    WriteFile(pipe, a, sizeof(*a), &n, NULL);
    FlushFileBuffers(pipe);
    InterlockedExchange64(&g_asked, (LONGLONG)GetTickCount64());
    InterlockedDecrement(&g_answering);
}

/* One question at a time on each of the pipe's instances: how it goes can
 * be asked while the disks are being listed */
static DWORD WINAPI serve(LPVOID pipe)
{
    SetupQuestion *q = HeapAlloc(GetProcessHeap(), 0, sizeof(*q));
    SetupAnswer *a = HeapAlloc(GetProcessHeap(), 0, sizeof(*a));
    if (!q || !a) return 1;
    for (;;) {
        if (ConnectNamedPipe(pipe, NULL) || GetLastError() == ERROR_PIPE_CONNECTED) answer(pipe, q, a);
        else Sleep(100);
        DisconnectNamedPipe(pipe);
    }
}

static HANDLE make_pipe(DWORD first)
{
    return CreateNamedPipeA(SETUP_PIPE, PIPE_ACCESS_DUPLEX | first, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                            PIPE_UNLIMITED_INSTANCES, sizeof(SetupAnswer), sizeof(SetupQuestion), 0, NULL);
}

int main(void)
{
    SetupMedia m;
    if (!HostMedia(&m)) { puts("setuphost: the installer's work; \"Install NovaOS\" starts it, as administrator"); return 1; }
    InitializeCriticalSection(&g_work);
    SetupInit();
    InterlockedExchange64(&g_asked, (LONGLONG)GetTickCount64());
    HANDLE p = make_pipe(FILE_FLAG_FIRST_PIPE_INSTANCE);
    if (p == INVALID_HANDLE_VALUE) return 0;            /* (another one is running) */
    /* (every instance has its thread: who asks may get any of them) */
    for (int i = 0; i < 3 && p != INVALID_HANDLE_VALUE; i++) {
        HANDLE t = CreateThread(NULL, 0, serve, p, 0, NULL);
        if (t) CloseHandle(t);
        else CloseHandle(p);
        p = i < 2 ? make_pipe(0) : INVALID_HANDLE_VALUE;
    }
    while (installing() || g_answering || (LONGLONG)GetTickCount64() - g_asked < IDLE_MS) Sleep(500);
    return 0;
}
