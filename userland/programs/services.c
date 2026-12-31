/*
 * services.exe — starts the automatic services at boot, and watches all
 * services from then on
 *
 *   services /autostart     (the desktop runs this once it is up)
 *   services /live          (... or this, on the installation media: only
 *                            the ones soon() names)
 *   services /watch         (... and this if that one ever ends: the
 *                            services that run go on, watched again)
 *   services                (lists the services and their state)
 *
 * NovaOS's service control manager lives in advapi32 (service.c): a
 * service is its key under HKLM\SYSTEM\CurrentControlSet\Services, and
 * nothing is running when the machine starts.  /autostart first marks
 * every service stopped (what the registry says about processes of the
 * last boot is stale), then starts each service whose Start is 2
 * (SERVICE_AUTO_START), after the services it depends on (DependOnService,
 * started whatever their own start type, as Windows does), and the ones
 * marked DelayedAutoStart last.  Each result goes to the kernel log, and
 * once they were all started the event SC_AutoStartComplete is set, as on
 * Windows.
 *
 * Then it stays.  It holds a handle to every service's process, whoever
 * started the service, and looks for new ones whenever the Services key
 * changes.  A service whose process ends without having reported
 * SERVICE_STOPPED has failed: that goes to the System log (7031 with what
 * will be done about it, 7034 when nothing will) and its failure actions
 * are carried out, as Windows' service control manager does
 * (ChangeServiceConfig2, sc failure): the nth failure takes the nth
 * action, later ones the last, and a while without a failure starts the
 * count again.  NovaOS's own services come back after 1, 5 and 30 seconds;
 * the fourth failure within ten minutes leaves them stopped.  Restarting
 * the PC over a service (SC_ACTION_REBOOT) is not done.
 */
#include <windows.h>
#include <winsvc.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define SERVICES_KEY L"SYSTEM\\CurrentControlSet\\Services"
#define MAX_SVC      256
#define MAX_ACTIONS  64
#ifndef PROCESS_QUERY_LIMITED_INFORMATION
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#endif

typedef struct {
    WCHAR name[128];
    DWORD start, type;
    bool  delayed, tried, ok;
    WCHAR deps[512];              /* DependOnService: names, each ended by 0, then 0 */
} Svc;

static Svc g_svc[MAX_SVC];
static int g_n;

static void say(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    char out[530];
    snprintf(out, sizeof(out), "[SVC] %s\n", line);
    OutputDebugStringA(out);
    fputs(out + 6, stdout);
}

static DWORD get_dword(HKEY k, const WCHAR *v, DWORD def)
{
    DWORD d, size = sizeof(d), type;
    return RegQueryValueExW(k, v, NULL, &type, (BYTE *)&d, &size) || type != REG_DWORD ? def : d;
}

static void set_dword(HKEY k, const WCHAR *v, DWORD d) { RegSetValueExW(k, v, 0, REG_DWORD, (const BYTE *)&d, sizeof(d)); }

static void load(bool reset)
{
    HKEY root;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, SERVICES_KEY, 0, KEY_READ, &root)) return;
    for (DWORD i = 0; g_n < MAX_SVC; i++) {
        WCHAR name[128];
        DWORD nl = 128;
        if (RegEnumKeyExW(root, i, name, &nl, NULL, NULL, NULL, NULL)) break;
        HKEY k;
        if (RegOpenKeyExW(root, name, 0, KEY_ALL_ACCESS, &k)) continue;
        Svc *s = &g_svc[g_n++];
        memset(s, 0, sizeof(*s));
        wcsncpy(s->name, name, 127);
        s->start = get_dword(k, L"Start", 3);
        s->type = get_dword(k, L"Type", 0x10);
        s->delayed = get_dword(k, L"DelayedAutoStart", 0) != 0;
        DWORD size = sizeof(s->deps) - 4, type;
        if (RegQueryValueExW(k, L"DependOnService", NULL, &type, (BYTE *)s->deps, &size) || type != REG_MULTI_SZ)
            s->deps[0] = 0;
        s->deps[size / 2] = 0;
        s->deps[size / 2 + 1] = 0;
        if (reset) {                      /* nothing runs yet in this boot */
            set_dword(k, L"NovaState", SERVICE_STOPPED);
            set_dword(k, L"NovaPid", 0);
        }
        RegCloseKey(k);
    }
    RegCloseKey(root);
}

static Svc *find(const WCHAR *name)
{
    for (int i = 0; i < g_n; i++) if (!_wcsicmp(g_svc[i].name, name)) return &g_svc[i];
    return NULL;
}

static bool start(SC_HANDLE scm, Svc *s, int depth)
{
    if (s->tried) return s->ok;
    s->tried = true;
    char n8[128];
    WideCharToMultiByte(CP_UTF8, 0, s->name, -1, n8, sizeof(n8), NULL, NULL);
    if (depth > 16) { say("%s: dependency loop", n8); return false; }
    for (const WCHAR *d = s->deps; *d; d += wcslen(d) + 1) {
        Svc *dep = find(d);
        if (!dep || dep->start == SERVICE_DISABLED || !start(scm, dep, depth + 1)) {
            char d8[128];
            WideCharToMultiByte(CP_UTF8, 0, d, -1, d8, sizeof(d8), NULL, NULL);
            say("%s: not started, the service it needs (%s) did not start", n8, d8);
            return false;
        }
    }
    SC_HANDLE h = OpenServiceW(scm, s->name, SERVICE_START | SERVICE_QUERY_STATUS);
    if (!h) { say("%s: cannot open it (error %lu)", n8, GetLastError()); return false; }
    s->ok = StartServiceW(h, 0, NULL) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING;
    if (s->ok) say("%s: started", n8);
    else say("%s: did not start (error %lu)", n8, GetLastError());
    CloseServiceHandle(h);
    return s->ok;
}

/* The ones a person notices first are started first, and are all that run
 * on the installation media: sound, Wi-Fi, the firewall's rules, and
 * Settings' update page */
static bool soon(const Svc *s)
{
    static const WCHAR *const name[] = { L"Audiosrv", L"WlanSvc", L"MpsSvc", L"NovaUpdate" };
    for (int i = 0; i < (int)(sizeof(name) / sizeof(name[0])); i++) if (!_wcsicmp(s->name, name[i])) return true;
    return false;
}

static int autostart(bool live)
{
    ULONGLONG since = GetTickCount64();
    load(true);
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!scm) { say("no service control manager (error %lu)", GetLastError()); return 1; }
    int want = 0, ok = 0;
    for (int pass = 0; pass < (live ? 1 : 3); pass++)       /* the delayed ones after the rest */
        for (int i = 0; i < g_n; i++) {
            Svc *s = &g_svc[i];
            if (s->start != SERVICE_AUTO_START || !(s->type & (SERVICE_WIN32_OWN_PROCESS | SERVICE_WIN32_SHARE_PROCESS))) continue;
            if (pass != (soon(s) ? 0 : s->delayed ? 2 : 1)) continue;
            want++;
            if (start(scm, s, 0)) ok++;
        }
    CloseServiceHandle(scm);
    say("Started %d of %d automatic services in %lu ms", ok, want, (unsigned long)(GetTickCount64() - since));
    return ok == want ? 0 : 1;
}

/* -----------------------------------------------------------------------
 * Watching
 * ----------------------------------------------------------------------- */
typedef struct Watched {
    struct Watched *next;
    WCHAR  name[257];
    HANDLE proc;                  /* the process that runs it; NULL: none seen, or it ended */
    DWORD  pid;                   /* ... its id, kept after it ended (one end counts once) */
    DWORD  failures;              /* since the count began */
    ULONGLONG last;               /* when it last failed */
    ULONGLONG due;                /* when @action is to be done; 0: nothing is */
    DWORD  action;
} Watched;

typedef struct {
    DWORD     reset, count;       /* seconds (INFINITE: never), actions */
    SC_ACTION act[MAX_ACTIONS];
} Actions;

typedef struct { WCHAR name[257]; DWORD action, failures; } Job;

static Watched *g_watched;

static HKEY open_service(const WCHAR *name)
{
    WCHAR path[400];
    HKEY k;
    _snwprintf(path, 400, L"%ls\\%ls", SERVICES_KEY, name);
    path[399] = 0;
    return RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_ALL_ACCESS, &k) ? NULL : k;
}

static void utf8(const WCHAR *w, char *out, int cap)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL)) snprintf(out, (size_t)cap, "?");
}

/* What the user knows it as */
static void display_name(const WCHAR *name, WCHAR *out, DWORD cap)
{
    HKEY k = open_service(name);
    DWORD n = (cap - 1) * sizeof(WCHAR), type = 0;
    out[0] = 0;
    if (k && (RegQueryValueExW(k, L"DisplayName", NULL, &type, (BYTE *)out, &n) || type != REG_SZ)) n = 0;
    if (k) RegCloseKey(k);
    else n = 0;
    out[n / sizeof(WCHAR)] = 0;
    if (!out[0]) { wcsncpy(out, name, cap - 1); out[cap - 1] = 0; }
}

static void event(DWORD id, WORD n, const WCHAR *s1, const WCHAR *s2, const WCHAR *s3, const WCHAR *s4)
{
    const WCHAR *s[4] = { s1, s2, s3, s4 };
    HANDLE h = RegisterEventSourceW(NULL, L"Service Control Manager");
    if (!h) return;
    ReportEventW(h, EVENTLOG_ERROR_TYPE, 0, 0xC0000000u | id, NULL, n, 0, s, NULL);
    DeregisterEventSource(h);
}

/* The service's failure actions (none: a count of 0) */
static void get_actions(HKEY k, Actions *a)
{
    BYTE v[sizeof(NovaFailureActions) + MAX_ACTIONS * sizeof(SC_ACTION)];
    NovaFailureActions head;
    DWORD n = sizeof(v), type = 0;
    a->reset = a->count = 0;
    if (RegQueryValueExW(k, L"FailureActions", NULL, &type, v, &n) || type != REG_BINARY || n < sizeof(head)) return;
    memcpy(&head, v, sizeof(head));
    DWORD room = (n - (DWORD)sizeof(head)) / sizeof(SC_ACTION);
    a->reset = head.reset;
    a->count = head.count < room ? head.count : room;
    memcpy(a->act, v + sizeof(head), a->count * sizeof(SC_ACTION));
}

/* NovaOS's own services come back by themselves, unless their failure
 * actions were changed (sc failure): given once, so taking them away lasts */
static void own_actions(void)
{
    static const WCHAR *const own[] = { L"PlugPlay", L"EventLog", L"wudfsvc", L"Spooler", L"NovaUpdate", L"WlanSvc", L"MpsSvc", L"Audiosrv" };
    static const struct { NovaFailureActions head; SC_ACTION act[4]; } v = {
        { 600, 0, 0, 4, sizeof(NovaFailureActions) },
        { { SC_ACTION_RESTART, 1000 }, { SC_ACTION_RESTART, 5000 }, { SC_ACTION_RESTART, 30000 }, { SC_ACTION_NONE, 0 } } };
    for (int i = 0; i < (int)(sizeof(own) / sizeof(own[0])); i++) {
        HKEY k = open_service(own[i]);
        if (!k) continue;
        if (!get_dword(k, L"NovaFailureActionsSet", 0)) {
            if (RegQueryValueExW(k, L"FailureActions", NULL, NULL, NULL, NULL))
                RegSetValueExW(k, L"FailureActions", 0, REG_BINARY, (const BYTE *)&v, sizeof(v));
            set_dword(k, L"NovaFailureActionsSet", 1);
        }
        RegCloseKey(k);
    }
}

/* The action's name in event 7031, as Windows words it */
static const WCHAR *action_name(DWORD a)
{
    return a == SC_ACTION_RESTART ? L"Restart the service" : L"Run the configured recovery program";
}

/* Service @w failed: note it, and when what its failure actions say is due */
static void failed(HKEY k, Watched *w, bool asked_to_stop)
{
    ULONGLONG now = GetTickCount64();
    static Actions a;
    get_actions(k, &a);
    if (w->failures && a.reset != INFINITE && now - w->last > (ULONGLONG)a.reset * 1000) w->failures = 0;
    w->failures++;
    w->last = now;
    SC_ACTION act = { SC_ACTION_NONE, 0 };
    if (a.count && !asked_to_stop) act = a.act[w->failures <= a.count ? w->failures - 1 : a.count - 1];
    WCHAR disp[260], times[16], ms[16];
    char n8[300];
    display_name(w->name, disp, 260);
    utf8(w->name, n8, sizeof(n8));
    _snwprintf(times, 16, L"%lu", (unsigned long)w->failures);
    _snwprintf(ms, 16, L"%lu", (unsigned long)act.Delay);
    if (act.Type == SC_ACTION_RESTART || act.Type == SC_ACTION_RUN_COMMAND) {
        w->action = act.Type;
        w->due = now + act.Delay;
        say("%s: ended unexpectedly (%lu), %s in %lu ms", n8, (unsigned long)w->failures,
            act.Type == SC_ACTION_RESTART ? "starting it again" : "running its recovery program", (unsigned long)act.Delay);
        event(7031, 4, disp, times, ms, action_name(act.Type));
    } else {
        w->due = 0;
        say("%s: ended unexpectedly (%lu), left stopped", n8, (unsigned long)w->failures);
        event(7034, 2, disp, times, NULL, NULL);
    }
}

static Watched *watched(const WCHAR *name)
{
    Watched *w;
    for (w = g_watched; w; w = w->next) if (!_wcsicmp(w->name, name)) return w;
    if (!(w = calloc(1, sizeof(*w)))) return NULL;
    wcsncpy(w->name, name, 256);
    w->next = g_watched;
    g_watched = w;
    return w;
}

/* Look at service @name (its key @k): take hold of a process that is new,
 * and see to one that has ended */
static void look(HKEY k, const WCHAR *name)
{
    if (!(get_dword(k, L"Type", 0) & (SERVICE_WIN32_OWN_PROCESS | SERVICE_WIN32_SHARE_PROCESS))) return;
    DWORD state = get_dword(k, L"NovaState", SERVICE_STOPPED), pid = get_dword(k, L"NovaPid", 0);
    Watched *w = watched(name);
    if (!w) return;
    if (w->proc && WaitForSingleObject(w->proc, 0) == WAIT_OBJECT_0) {
        CloseHandle(w->proc);
        w->proc = NULL;
        if (state == SERVICE_STOPPED && get_dword(k, L"NovaExitCode", 0) &&
            get_dword(k, L"FailureActionsOnNonCrashFailures", 0)) failed(k, w, false);   /* (it said so, with an error) */
    }
    if (state == SERVICE_STOPPED || !pid) return;
    if (pid != w->pid) {                                     /* a process not seen before */
        if (w->proc) CloseHandle(w->proc);
        w->proc = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        w->pid = pid;
        if (w->proc && WaitForSingleObject(w->proc, 0) == WAIT_OBJECT_0) { CloseHandle(w->proc); w->proc = NULL; }
    }
    if (w->proc) return;
    /* It ended, and its key still says it runs.  Before it connected to the
     * control manager that is StartService's to report; it is waiting. */
    if (!get_dword(k, L"NovaConnected", 0)) return;
    if (get_dword(k, L"NovaPid", 0) != pid) return;          /* (started again meanwhile) */
    set_dword(k, L"NovaState", SERVICE_STOPPED);
    set_dword(k, L"NovaPid", 0);
    failed(k, w, state == SERVICE_STOP_PENDING);
}

static void look_at_all(void)
{
    HKEY root;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, SERVICES_KEY, 0, KEY_READ, &root)) return;
    for (DWORD i = 0;; i++) {
        WCHAR name[257];
        DWORD n = 257;
        if (RegEnumKeyExW(root, i, name, &n, NULL, NULL, NULL, NULL)) break;
        HKEY k = open_service(name);
        if (!k) continue;
        look(k, name);
        RegCloseKey(k);
    }
    RegCloseKey(root);
}

/* Carry out a failure action, on a thread of its own: a start takes as
 * long as the service does */
static DWORD WINAPI act(void *arg)
{
    Job *j = arg;
    char n8[300];
    DWORD err = 0;
    utf8(j->name, n8, sizeof(n8));
    if (j->action == SC_ACTION_RESTART) {
        SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
        SC_HANDLE h = scm ? OpenServiceW(scm, j->name, SERVICE_START) : NULL;
        if (!h || !StartServiceW(h, 0, NULL)) err = GetLastError();
        if (h) CloseServiceHandle(h);
        if (scm) CloseServiceHandle(scm);
        if (err == ERROR_SERVICE_ALREADY_RUNNING) err = 0;   /* (someone was quicker) */
    } else {                                                 /* its command; %1% is the number of failures */
        WCHAR raw[1024], cmd[1100];
        DWORD n = sizeof(raw) - sizeof(WCHAR), type = 0;
        HKEY k = open_service(j->name);
        if (!k || RegQueryValueExW(k, L"FailureCommand", NULL, &type, (BYTE *)raw, &n)) err = ERROR_FILE_NOT_FOUND;
        if (k) RegCloseKey(k);
        if (!err) {
            raw[n / sizeof(WCHAR)] = 0;
            WCHAR *at = wcsstr(raw, L"%1%");
            if (at) { *at = 0; _snwprintf(cmd, 1100, L"%ls%lu%ls", raw, (unsigned long)j->failures, at + 3); }
            else _snwprintf(cmd, 1100, L"%ls", raw);
            cmd[1099] = 0;
            STARTUPINFOW si;
            PROCESS_INFORMATION pi;
            memset(&si, 0, sizeof(si));
            si.cb = sizeof(si);
            if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            } else err = GetLastError();
        }
    }
    if (err) {
        WCHAR disp[260], text[300], num[16];
        display_name(j->name, disp, 260);
        if (!FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, err, 0, text, 300, NULL))
            _snwprintf(text, 300, L"Error %lu", (unsigned long)err);
        _snwprintf(num, 16, L"%lu", (unsigned long)j->action);
        say("%s: its recovery failed (error %lu)", n8, (unsigned long)err);
        event(7032, 4, num, action_name(j->action), disp, text);
    } else say("%s: %s", n8, j->action == SC_ACTION_RESTART ? "started again" : "ran its recovery program");
    free(j);
    return 0;
}

static int watch(HANDLE mine)
{
    HANDLE changed = CreateEventW(NULL, FALSE, FALSE, NULL);
    HKEY root;
    if (!mine || !changed || RegOpenKeyExW(HKEY_LOCAL_MACHINE, SERVICES_KEY, 0, KEY_READ, &root)) return 1;
    bool first = true;
    for (;;) {
        /* asked before looking, so a change made meanwhile is not missed */
        LSTATUS notify = RegNotifyChangeKeyValue(root, TRUE, REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET, changed, TRUE);
        look_at_all();
        HANDLE h[MAXIMUM_WAIT_OBJECTS];
        DWORD n = 1, wait = notify ? 1000 : INFINITE;
        h[0] = changed;
        ULONGLONG now = GetTickCount64();
        for (Watched *w = g_watched; w; w = w->next) {
            if (w->due && w->due <= now) {
                Job *j = calloc(1, sizeof(*j));
                if (j) {
                    wcscpy(j->name, w->name);
                    j->action = w->action;
                    j->failures = w->failures;
                    HANDLE t = CreateThread(NULL, 0, act, j, 0, NULL);
                    if (t) CloseHandle(t);
                    else free(j);
                }
                w->due = 0;
            } else if (w->due && w->due - now < wait) wait = (DWORD)(w->due - now);
            if (w->proc && n < MAXIMUM_WAIT_OBJECTS) h[n++] = w->proc;
            else if (w->proc && wait > 1000) wait = 1000;   /* (more than one wait takes: looked at each second) */
        }
        if (first) say("Watching %lu services", (unsigned long)(n - 1));
        first = false;
        WaitForMultipleObjects(n, h, FALSE, wait);
        Sleep(50);                                           /* (a service writes several values at once) */
    }
}

static int list(void)
{
    load(false);
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    static const char *states[] = { "?", "stopped", "starting", "stopping", "running", "continuing", "pausing", "paused" };
    static const char *starts[] = { "boot", "system", "automatic", "manual", "disabled" };
    for (int i = 0; i < g_n; i++) {
        SERVICE_STATUS st;
        memset(&st, 0, sizeof(st));
        SC_HANDLE h = scm ? OpenServiceW(scm, g_svc[i].name, SERVICE_QUERY_STATUS) : NULL;
        if (h) { QueryServiceStatus(h, &st); CloseServiceHandle(h); }
        printf("%-32ls %-9s %s%s\n", g_svc[i].name, st.dwCurrentState < 8 ? states[st.dwCurrentState] : "?",
               g_svc[i].start < 5 ? starts[g_svc[i].start] : "?", g_svc[i].delayed ? " (delayed)" : "");
    }
    if (scm) CloseServiceHandle(scm);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) return list();
    bool live = !_stricmp(argv[1] + 1, "live"), begin = live || !_stricmp(argv[1] + 1, "autostart");
    if ((argv[1][0] != '/' && argv[1][0] != '-') || (!begin && _stricmp(argv[1] + 1, "watch"))) {
        printf("Usage: services [/autostart | /live | /watch]\n");
        return 1;
    }
    HANDLE mine = CreateEventW(NULL, TRUE, FALSE, NOVA_SVC_WATCH);
    if (!mine || GetLastError() == ERROR_ALREADY_EXISTS) {   /* (a second start would take the services for stopped) */
        printf("The services are being watched already.\n");
        return 1;
    }
    /* (ntdll_audio.c waits for it: every program may) */
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;0x100000;;;WD)(A;;0x100000;;;AC)", 1, &sa.lpSecurityDescriptor, NULL);
    HANDLE started = CreateEventW(&sa, TRUE, FALSE, L"Global\\SC_AutoStartComplete");
    own_actions();
    if (begin) autostart(live);
    if (started) SetEvent(started);
    return watch(mine);
}
