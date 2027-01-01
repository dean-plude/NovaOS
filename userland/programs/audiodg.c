/*
 * audiodg.exe — Windows Audio ("Audiosrv"): the mixer
 *
 * Programs' streams are memory they share with this service, and the sound
 * cards' rings are the kernel's (novasound.h has both sides).  One thread
 * mixes, woken on every tick, above every program (mix.c); others answer
 * the pipe, on which programs announce their streams and ask about devices
 * (devices.c), and speak with Bluetooth headsets (headset.c).
 *
 * Should it end, services.exe starts it again: the devices are silent
 * meanwhile, and the programs' streams, which lost nothing, announce
 * themselves again.
 */
#include "audiodg/audiodg.h"
#include <winsvc.h>
#include <stdarg.h>

SRWLOCK g_lock = SRWLOCK_INIT;
INT_PTR g_cards;
static HANDLE g_ready;
static unsigned g_me;                                 /* another number than the last mixer's (NovaSoundShare's @mixer) */
static SERVICE_STATUS_HANDLE g_status;
static SERVICE_STATUS g_st;

void Say(const char *fmt, ...)
{
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(line) - 2) n = sizeof(line) - 2;
    strcpy(line + n, "\n");
    OutputDebugStringA(line);
}

/* -----------------------------------------------------------------------
 * The pipe
 * ----------------------------------------------------------------------- */
/* The program at the other end of @pipe has a stream in its section @there */
static bool open_stream(HANDLE pipe, HANDLE there, bool input)
{
    ULONG pid = 0;
    HANDLE section = NULL, p = GetNamedPipeClientProcessId(pipe, &pid) ? OpenProcess(0x0040 /* PROCESS_DUP_HANDLE */ | SYNCHRONIZE, FALSE, pid) : NULL;
    struct { PVOID base; ULONG attributes; LARGE_INTEGER size; } about = { 0 };
    NovaSoundShare *m = NULL;
    if (!p) return false;
    /* (never a file's: another program could cut that one short) */
    if (DuplicateHandle(p, there, GetCurrentProcess(), &section, 0, FALSE, DUPLICATE_SAME_ACCESS) &&
        NT_SUCCESS(NtQuerySection(section, 0 /* SectionBasicInformation */, &about, sizeof(about), NULL)) &&
        !(about.attributes & 0x800000 /* SEC_FILE */) && about.size.QuadPart > NOVASOUND_FRAMES)
        m = MapViewOfFile(section, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 0);
    if (section) CloseHandle(section);
    bool ok = false, had = false;
    if (m) {
        AcquireSRWLockExclusive(&g_lock);
        had = m->mixer == g_me;                       /* (it was only slow to hear from this one) */
        ok = !had && (m->mixer || DeviceFor(input, 0)) && StreamAdd(m, (size_t)about.size.QuadPart, p);
        if (ok) m->mixer = g_me;
        ReleaseSRWLockExclusive(&g_lock);
    }
    if (ok) return true;                              /* (@m and @p are the stream's) */
    if (m) UnmapViewOfFile(m);
    CloseHandle(p);
    return had;
}

static void answer(HANDLE pipe)
{
    NovaSoundAsk q;
    DWORD n = 0;
    for (int i = 0; i < 100 && PeekNamedPipe(pipe, NULL, 0, NULL, &n, NULL) && !n; i++) Sleep(i < 20 ? 1 : 10);   /* (one that says nothing: a second) */
    if (!n || !ReadFile(pipe, &q, sizeof(q), &n, NULL) || n != sizeof(q)) return;
    memset(q.device, 0, sizeof(q.device));
    q.count = 0;
    if (q.op == SOUNDC_OPEN) q.ok = open_stream(pipe, (HANDLE)(ULONG_PTR)q.section, q.input != 0);
    else {
        AcquireSRWLockExclusive(&g_lock);
        q.ok = DevicesAsk(&q);
        ReleaseSRWLockExclusive(&g_lock);
    }
    WriteFile(pipe, &q, sizeof(q), &n, NULL);
    FlushFileBuffers(pipe);
}

static DWORD WINAPI serve(LPVOID arg)
{
    (void)arg;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    ConvertStringSecurityDescriptorToSecurityDescriptorA("D:(A;;GRGW;;;WD)(A;;GRGW;;;AC)(A;;GA;;;SY)S:(ML;;NW;;;LW)", 1, &sa.lpSecurityDescriptor, NULL);
    HANDLE p = CreateNamedPipeA(NOVASOUND_PIPE, PIPE_ACCESS_DUPLEX, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                                PIPE_UNLIMITED_INSTANCES, sizeof(NovaSoundAsk), sizeof(NovaSoundAsk), 0, &sa);
    if (p == INVALID_HANDLE_VALUE) { Say("[AUDIO] No pipe (error %lu)", GetLastError()); return 1; }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);        /* (of the real-time class: still above the programs) */
    WaitForSingleObject(g_ready, INFINITE);                             /* (the devices are known) */
    for (;;) {
        if (ConnectNamedPipe(p, NULL) || GetLastError() == ERROR_PIPE_CONNECTED) answer(p);
        else Sleep(100);
        DisconnectNamedPipe(p);
    }
}

/* -----------------------------------------------------------------------
 * The service
 * ----------------------------------------------------------------------- */
static void report(DWORD state)
{
    g_st.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_st.dwCurrentState = state;
    g_st.dwControlsAccepted = 0;
    SetServiceStatus(g_status, &g_st);
}

static DWORD WINAPI handler(DWORD control, DWORD type, LPVOID data, LPVOID ctx)
{
    (void)type; (void)data; (void)ctx;
    return control == SERVICE_CONTROL_INTERROGATE ? 0 : ERROR_CALL_NOT_IMPLEMENTED;
}

static void WINAPI service_main(DWORD argc, LPWSTR *argv)
{
    (void)argc;
    static NovaSoundState s;
    LARGE_INTEGER f, now;
    g_status = RegisterServiceCtrlHandlerExW(argv[0], handler, NULL);
    g_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    /* 19, with the kernel's own threads that must never wait: a few
     * microseconds each tick */
    SetPriorityClass(GetCurrentProcess(), REALTIME_PRIORITY_CLASS);
    SetThreadPriority(GetCurrentThread(), -5);
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&now);
    g_me = (unsigned)now.QuadPart | 1;
    DevicesLoad();
    while (!(g_cards = NtNovaAudioCtl(0, SOUND_OPEN, 0, NULL))) Sleep(100);    /* (the last one may still be ending) */
    for (int i = 0; i < 4; i++) CloseHandle(CreateThread(NULL, 0, serve, NULL, 0, NULL));
    CloseHandle(CreateThread(NULL, 0, Headsets, NULL, 0, NULL));
    for (bool first = true;; first = false) {
        if (NtNovaAudioCtl(g_cards, SOUND_TICK, 0, &s)) { Sleep(NOVASOUND_TICK_MS); continue; }
        QueryPerformanceCounter(&now);
        AcquireSRWLockExclusive(&g_lock);
        HeadsetCards(&s);
        DevicesLook(&s, first);
        Mix((ULONGLONG)now.QuadPart, (unsigned)((ULONGLONG)now.QuadPart / ((ULONGLONG)f.QuadPart / 1000)));
        ReleaseSRWLockExclusive(&g_lock);
        if (!first) continue;
        SetEvent(g_ready);
        report(SERVICE_RUNNING);
    }
}

int main(void)
{
    SERVICE_TABLE_ENTRYW table[] = { { (LPWSTR)L"Audiosrv", service_main }, { NULL, NULL } };
    if (StartServiceCtrlDispatcherW(table)) return 0;
    printf("audiodg: Windows Audio, the mixer; the service control manager starts it (error %lu)\n", (unsigned long)GetLastError());
    return 1;
}
