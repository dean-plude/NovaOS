/*
 * mpssvc.exe — the firewall service ("MpsSvc", Windows Defender Firewall)
 *
 * It keeps the firewall's profiles and rules (mpssvc/rules.c) and the list
 * of networks (mpssvc/networks.c), and gives the kernel's filter engine
 * what is in force on the network the PC is on (novafw.h's NovaFwPolicy),
 * again whenever something changes.  The engine keeps the last it was
 * given, so the PC stays protected while this service is started again.
 *
 * hnetcfg.dll, netprofm.dll, netsh and Settings ask on its pipe
 * (userland/firewall/fwask.h).  Anyone may read; changes need an
 * administrator.
 */
#include "mpssvc/mpssvc.h"
#include <winsvc.h>
#include <stdarg.h>

#define RtlGenRandom SystemFunction036
__declspec(dllimport) BOOLEAN WINAPI RtlGenRandom(PVOID buf, ULONG n);

static SRWLOCK g_lock = SRWLOCK_INIT;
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

void NewId(char out[40])
{
    BYTE b[16];
    RtlGenRandom(b, sizeof(b));
    b[6] = (b[6] & 0x0F) | 0x40;                      /* a version 4 GUID */
    b[8] = (b[8] & 0x3F) | 0x80;
    snprintf(out, 40, "{%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X}", b[0], b[1], b[2], b[3], b[4],
             b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

/* The program at the other end is an administrator's (elevated), or the system */
static bool is_admin(HANDLE pipe)
{
    static const BYTE system_sid[] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };
    static const BYTE admins_sid[] = { 1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x20, 2, 0, 0 };
    ULONG pid = 0;
    DWORD n;
    HANDLE t = NULL, p = GetNamedPipeClientProcessId(pipe, &pid) ? OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pid) : NULL;
    bool yes = false;
    if (p && OpenProcessToken(p, TOKEN_QUERY, &t)) {
        DWORD cap = 8192;
        TOKEN_GROUPS *g = malloc(cap);
        if (g && GetTokenInformation(t, TokenUser, g, cap, &n)) yes = EqualSid(((TOKEN_USER *)g)->User.Sid, (PSID)system_sid);
        if (g && !yes && GetTokenInformation(t, TokenGroups, g, cap, &n))
            for (DWORD i = 0; i < g->GroupCount && !yes; i++)
                yes = (g->Groups[i].Attributes & SE_GROUP_ENABLED) && !(g->Groups[i].Attributes & SE_GROUP_USE_FOR_DENY_ONLY) &&
                      EqualSid(g->Groups[i].Sid, (PSID)admins_sid);
        free(g);
    }
    if (t) CloseHandle(t);
    if (p) CloseHandle(p);
    return yes;
}

static void answer(HANDLE pipe)
{
    NovaFwAsk q;
    DWORD n = 0;
    for (int i = 0; i < 100 && PeekNamedPipe(pipe, NULL, 0, NULL, &n, NULL) && !n; i++) Sleep(i < 20 ? 1 : 10);   /* (one that says nothing: a second) */
    if (!n || !ReadFile(pipe, &q, sizeof(q), &n, NULL) || n != sizeof(q)) return;
    bool network = q.op == NOVAFWC_CURRENT || (q.op >= NOVAFWC_NETWORK_GET && q.op <= NOVAFWC_NETWORK_ASKED);
    bool changes = q.op == NOVAFWC_PROFILE_SET || q.op == NOVAFWC_NETWORK_SET || q.op == NOVAFWC_RESTORE_DEFAULTS ||
                   (q.op >= NOVAFWC_RULE_ADD && q.op <= NOVAFWC_RULE_DELETE);
    q.result = 0;
    if (changes && !is_admin(pipe)) q.hr = NOVAWFP_E_ACCESS_DENIED;
    else {
        AcquireSRWLockExclusive(&g_lock);
        q.hr = network ? NetworksAsk(&q) : RulesAsk(&q);
        if (changes && !q.hr) RulesApply(NetworksProfile(), NetworksAdapter());
        ReleaseSRWLockExclusive(&g_lock);
    }
    WriteFile(pipe, &q, sizeof(q), &n, NULL);
    FlushFileBuffers(pipe);
}

static DWORD WINAPI serve(LPVOID arg)
{
    (void)arg;
    HANDLE p = CreateNamedPipeA(FIREWALL_PIPE, PIPE_ACCESS_DUPLEX, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                                PIPE_UNLIMITED_INSTANCES, sizeof(NovaFwAsk), sizeof(NovaFwAsk), 0, NULL);
    if (p == INVALID_HANDLE_VALUE) { Say("[FIREWALL] No pipe (error %lu)", GetLastError()); return 1; }
    for (;;) {
        if (ConnectNamedPipe(p, NULL) || GetLastError() == ERROR_PIPE_CONNECTED) answer(p);
        else Sleep(100);
        DisconnectNamedPipe(p);
    }
}

static void look(bool first)
{
    AcquireSRWLockExclusive(&g_lock);
    if (NetworksLook() || first) RulesApply(NetworksProfile(), NetworksAdapter());
    ReleaseSRWLockExclusive(&g_lock);
}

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
    g_status = RegisterServiceCtrlHandlerExW(argv[0], handler, NULL);
    RulesLoad();
    look(true);                                       /* (in force before it says it runs) */
    for (int i = 0; i < 4; i++) CloseHandle(CreateThread(NULL, 0, serve, NULL, 0, NULL));
    report(SERVICE_RUNNING);
    for (;;) {
        Sleep(1000);
        look(false);
    }
}

int main(void)
{
    SERVICE_TABLE_ENTRYW table[] = { { (LPWSTR)L"MpsSvc", service_main }, { NULL, NULL } };
    if (StartServiceCtrlDispatcherW(table)) return 0;
    printf("mpssvc: the firewall service; the service control manager starts it (error %lu)\n", (unsigned long)GetLastError());
    return 1;
}
