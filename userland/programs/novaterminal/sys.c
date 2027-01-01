/*
 * sys.c — what the Terminal asks of Windows and the kernel: a pseudo
 * console with a program on it (term.h)
 *
 * A thread of its own starts the program, because loading a large one, or
 * the person at UAC's prompt, may take a while; then it waits for output or
 * the program's end and ticks the window.  The rest is the window's thread's.
 */
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "term.h"
#include "../../include/novaconhost.h"

#define CTRL_C_EXIT 0xC000013Au
#define TICK_REST   10                                   /* ms between ticks, for the window to draw and take keys */

struct SysJob {
    volatile LONG refs, state;
    HWND   window;
    HANDLE console, process;
    ConHost *host;                                       /* of the console */
    HANDLE stop, served;                                 /* events */
    char  *exe, *cmdline, cwd[T_PATH_MAX];
    bool   sudo;
    char   error[160];
};

__declspec(dllimport) void UiWake(void *hwnd);           /* novaui.h's */

static NTSTATUS console_call(const SysJob *j, ULONG op, void *buf, ULONG len, ULONG *res)
{
    return NtNovaConsole(j->console, op, buf, len, res);
}

static void job_release(SysJob *j)
{
    if (InterlockedDecrement(&j->refs)) return;
    if (j->process) CloseHandle(j->process);
    ConHostEnd(j->host);
    if (j->console) CloseHandle(j->console);
    if (j->stop) CloseHandle(j->stop);
    if (j->served) CloseHandle(j->served);
    free(j->exe);
    free(j->cmdline);
    free(j);
}

/* The program of @j, on its console: false with j->error */
static bool start(SysJob *j)
{
    NOVA_CREATE_PROCESS io;
    memset(&io, 0, sizeof(io));
    io.PseudoConsole = j->console;
    io.Flags = j->sudo ? 4 : 0;                          /* (suspended) */
    NTSTATUS st = NtNovaCreateProcess(j->exe, j->cmdline, j->cwd, &io);
    if (!NT_SUCCESS(st)) {
        NovaSysExit q;
        memset(&q, 0, sizeof(q));                        /* (process 0: why the last one did not start) */
        NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_EXIT, &q);
        snprintf(j->error, sizeof(j->error), "%s", q.why[0] ? q.why : "The program could not be started.");
        return false;
    }
    j->process = io.Process;
    if (j->sudo) {                                       /* as Windows 11's sudo does inline: in this window */
        st = NtNovaAccount(NOVA_ACCOUNT_ELEVATE, io.Process, 0, 0, 0, 0);
        if (NT_SUCCESS(st)) ResumeThread(io.Thread);
        else {
            TerminateProcess(io.Process, 1);
            snprintf(j->error, sizeof(j->error), "%s",
                     st == (NTSTATUS)0xC0000120 /* STATUS_CANCELLED */ ? "The operation was canceled by the user."
                                                                       : "Access is denied (UAC)");
        }
    }
    CloseHandle(io.Thread);
    return NT_SUCCESS(st);
}

static DWORD WINAPI watch(LPVOID arg)
{
    SysJob *j = arg;
    if (j->state == SYS_STARTING) {
        bool ok = start(j);
        InterlockedExchange(&j->state, ok ? SYS_RUNNING : SYS_FAILED);
        UiWake(j->window);
        if (!ok) { job_release(j); return 0; }
    }
    HANDLE any[3] = { j->stop, j->process, ConHostOutput(j->host) }, rest[2] = { j->stop, j->served };
    for (;;) {
        DWORD r = WaitForMultipleObjects(3, any, FALSE, INFINITE);
        if (r != WAIT_OBJECT_0 + 1 && r != WAIT_OBJECT_0 + 2) break;
        if (r == WAIT_OBJECT_0 + 1) InterlockedExchange(&j->state, SYS_ENDED);
        UiWake(j->window);
        if (r == WAIT_OBJECT_0 + 1) break;               /* (the window reads what is left) */
        if (WaitForMultipleObjects(2, rest, FALSE, INFINITE) != WAIT_OBJECT_0 + 1 ||
            WaitForSingleObject(j->stop, TICK_REST) != WAIT_TIMEOUT) break;
    }
    /* A window closed while the program was still starting: it ends too */
    if (WaitForSingleObject(j->stop, 0) == WAIT_OBJECT_0 && j->state != SYS_ENDED) TerminateProcess(j->process, CTRL_C_EXIT);
    job_release(j);
    return 0;
}

static SysJob *job_new(void *window)
{
    SysJob *j = calloc(1, sizeof(*j));
    if (!j) return NULL;
    j->refs = 1;
    j->window = window;
    j->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    j->served = CreateEventW(NULL, FALSE, FALSE, NULL);
    return j;
}

/* The console is this window's from now on, and the thread watches it */
static bool job_go(SysJob *j, int cols, int rows)
{
    NovaConInfo i;
    j->host = ConHostNew(j->console, cols, rows, 0);
    if (!j->host || !j->stop || !j->served || !NT_SUCCESS(console_call(j, CON_HOST_INFO, &i, sizeof(i), NULL))) return false;
    InterlockedIncrement(&j->refs);
    HANDLE t = CreateThread(NULL, 0, watch, j, 0, NULL);
    if (!t) { InterlockedDecrement(&j->refs); return false; }
    CloseHandle(t);
    return true;
}

SysJob *SysStart(void *window, const char *exe, const char *cmdline, bool sudo, int cols, int rows)
{
    SysJob *j = job_new(window);
    if (!j) return NULL;
    j->state = SYS_STARTING;
    j->sudo = sudo;
    j->exe = _strdup(exe);
    j->cmdline = _strdup(cmdline);
    current_folder(j->cwd, sizeof(j->cwd));
    if (j->exe && j->cmdline &&
        NT_SUCCESS(NtNovaConsole(0, CON_PSEUDO_CREATE, &j->console, (ULONG)cols | (ULONG)rows << 16, NULL)) &&
        job_go(j, cols, rows)) return j;
    job_release(j);
    return NULL;
}

/* The command line after the program's name */
static const WCHAR *arguments(void)
{
    const WCHAR *c = GetCommandLineW();
    bool q = false;
    for (; *c && (q || *c != ' '); c++) if (*c == '"') q = !q;
    while (*c == ' ') c++;
    return c;
}

static char *utf8(const WCHAR *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = n > 0 ? malloc((size_t)n) : NULL;
    if (s) WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

char *SysRunArg(void)
{
    const WCHAR *c = arguments();
    return _wcsnicmp(c, L"/run ", 5) ? NULL : utf8(c + 5);
}

/* "/console CONSOLE PROCESS TITLE": two handles this process was given
 * (kernel32's CreateProcess) */
SysJob *SysAdopt(void *window, int cols, int rows, char *title, int cap)
{
    unsigned long long con, proc;
    int at = 0;
    char *args = utf8(arguments());
    bool ours = args && sscanf(args, "/console %llx %llx %n", &con, &proc, &at) == 2 && at;
    SysJob *j = ours ? job_new(window) : NULL;
    if (j) {
        snprintf(title, (size_t)cap, "%s", args + at);
        j->state = SYS_RUNNING;
        j->console = (HANDLE)(ULONG_PTR)con;
        j->process = (HANDLE)(ULONG_PTR)proc;
        console_call(j, CON_HOST_RESIZE, NULL, (ULONG)cols | (ULONG)rows << 16, NULL);
        if (!job_go(j, cols, rows)) { job_release(j); j = NULL; }
    }
    free(args);
    return j;
}

int SysState(const SysJob *j, const char **error)
{
    if (error) *error = j->error;
    return j->state;
}

int SysRead(SysJob *j, char *buf, int cap)
{
    int n = ConHostRead(j->host, buf, cap);
    return n > 0 ? n : 0;
}

void SysServed(SysJob *j) { SetEvent(j->served); }

void SysModes(const SysJob *j, NovaConInfo *out)
{
    memset(out, 0, sizeof(*out));
    console_call(j, CON_HOST_INFO, out, sizeof(*out), NULL);
    out->cursor = ConHostCursor(j->host);
}

void SysSize(SysJob *j, int cols, int rows)
{
    ConHostResize(j->host, cols, rows, 0);
}

static NovaConKey press(unsigned vk, unsigned scan, unsigned ch, unsigned ctrl)
{
    return (NovaConKey){ .type = 1, .down = 1, .repeat = 1, .vk = (unsigned short)vk, .scan = (unsigned short)scan,
                         .ch = (unsigned short)ch, .ctrl = ctrl };
}

/* Keys the program has no room for yet wait a moment, then are dropped */
static void push(SysJob *j, NovaConKey *r, int n)
{
    for (int tries = 0; n > 0 && tries < 100; tries++) {
        ULONG put = 0;
        if (!NT_SUCCESS(console_call(j, CON_HOST_KEYS, r, (ULONG)n, &put))) return;
        r += put;
        n -= (int)put;
        if (n > 0) Sleep(10);
    }
}

void SysKey(SysJob *j, unsigned vk, unsigned scan, unsigned ch, unsigned ctrl)
{
    NovaConKey r = press(vk, scan, ch, ctrl);
    push(j, &r, 1);
}

void SysText(SysJob *j, const char *s, int len)
{
    WCHAR *w = malloc(((size_t)len + 1) * sizeof(*w));
    NovaConKey *r = malloc(((size_t)len + 1) * sizeof(*r));
    int n = w && r ? MultiByteToWideChar(CP_UTF8, 0, s, len, w, len) : 0;
    for (int i = 0; i < n; i++) {
        unsigned c = w[i] == '\n' ? '\r' : w[i];
        unsigned vk = c == '\r' || c == 8 || c == 9 || c == 0x1B || c == ' ' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ? c
                    : c >= 'a' && c <= 'z' ? c - 32 : 0;
        r[i] = press(vk, 0, c, 0);
    }
    push(j, r, n);
    free(r);
    free(w);
}

void SysEof(SysJob *j) { console_call(j, CON_PSEUDO_EOF, NULL, 0, NULL); }

void SysInterrupt(SysJob *j)
{
    console_call(j, CON_HOST_KILL, NULL, CTRL_C_EXIT, NULL);
    if (j->process) TerminateProcess(j->process, CTRL_C_EXIT);   /* (it may have left the console) */
}

void SysExit(SysJob *j, NovaSysExit *out)
{
    memset(out, 0, sizeof(*out));
    out->process = (unsigned long long)(ULONG_PTR)j->process;
    NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_EXIT, out);
}

void SysEnd(SysJob *j, bool kill)
{
    if (kill) console_call(j, CON_HOST_KILL, NULL, CTRL_C_EXIT, NULL);
    else console_call(j, CON_HOST_LEAVE, NULL, 0, NULL);
    j->window = NULL;
    SetEvent(j->stop);
    job_release(j);
}

static void serial(unsigned op, const char *s, int len)
{
    NovaSysSerial q = { op, (unsigned)len, (unsigned long long)(ULONG_PTR)s };
    NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_SERIAL, &q);
}
void SysSerial(const char *s, int len) { if (len > 0) serial(NOVASYS_SERIAL_WRITE, s, len); }
void SysSerialOn(bool on) { serial(on ? NOVASYS_SERIAL_ON : NOVASYS_SERIAL_OFF, NULL, 0); }

void SysVersion(char *out, int cap)
{
    NovaSysInfo i;
    memset(&i, 0, sizeof(i));
    NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_INFO, &i);
    snprintf(out, (size_t)cap, "%s", i.version);
}

bool SysMaximized(void *window) { return IsZoomed(window); }
