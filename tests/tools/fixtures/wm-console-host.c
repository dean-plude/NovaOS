/* Run as a medium-integrity caller on an ordinary SURFACES_ONLY desktop.
 * The test uses only its own children and the Terminal hosts it creates. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define ELEMENTS(array) (sizeof(array) / sizeof((array)[0]))
static const WCHAR quoted_argument[] = L"spaces, \"quotes\", and a trailing slash\\";
static const DWORD ready_marker = 0x4e434f4e;
static WCHAR self[MAX_PATH];

static void quote(WCHAR **out, const WCHAR *argument)
{
    *(*out)++ = L'"';
    for (;;) {
        const WCHAR *start = argument;
        while (*argument == L'\\') ++argument;
        for (const WCHAR *p = start; p < argument; ++p) {
            *(*out)++ = L'\\';
            if (!*argument || *argument == L'"') *(*out)++ = L'\\';
        }
        if (!*argument) break;
        if (*argument == L'"') *(*out)++ = L'\\';
        *(*out)++ = *argument++;
    }
    *(*out)++ = L'"';
    **out = 0;
}

static BOOL start(DWORD flags, LPCWSTR mode, LPCWSTR cwd, HANDLE report, PROCESS_INFORMATION *pi)
{
    WCHAR command[MAX_PATH * 4], numeric[32];
    WCHAR *end = command;
    quote(&end, self);
    swprintf(end, ELEMENTS(command) - (size_t)(end - command), L" %ls", mode);
    STARTUPINFOEXW startup = {0};
    startup.StartupInfo.cb = sizeof(STARTUPINFOW);
    SIZE_T bytes = 0;
    BOOL initialized = FALSE, started = FALSE;
    if (report) {
        swprintf(numeric, ELEMENTS(numeric), L"%lu", (DWORD)(ULONG_PTR)report);
        end += lstrlenW(end);
        *end++ = L' ';
        quote(&end, numeric);
        *end++ = L' ';
        quote(&end, cwd);
        *end++ = L' ';
        quote(&end, quoted_argument);
        InitializeProcThreadAttributeList(NULL, 1, 0, &bytes);
        startup.lpAttributeList = HeapAlloc(GetProcessHeap(), 0, bytes);
        if (!startup.lpAttributeList ||
            !InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes))
            goto done;
        initialized = TRUE;
        if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                       &report, sizeof(report), NULL, NULL)) goto done;
        startup.StartupInfo.cb = sizeof(startup);
        flags |= EXTENDED_STARTUPINFO_PRESENT;
    }
    started = CreateProcessW(self, command, NULL, NULL, report != NULL, flags, NULL, cwd,
                             &startup.StartupInfo, pi);
done:
    if (initialized) DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (startup.lpAttributeList) HeapFree(GetProcessHeap(), 0, startup.lpAttributeList);
    return started;
}

static BOOL same_process_information(const PROCESS_INFORMATION *pi)
{
    return pi->hProcess && pi->hThread && GetProcessId(pi->hProcess) == pi->dwProcessId &&
           GetThreadId(pi->hThread) == pi->dwThreadId;
}

static BOOL deny_late_elevation(HANDLE process)
{
    typedef LONG (NTAPI *AccountCall)(ULONG, PVOID, ULONG, PVOID, ULONG, PULONG);
    AccountCall account = (AccountCall)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtNovaAccount");
    return account && account(14, process, 0, NULL, 0, NULL) == (LONG)0xC0000022; /* ELEVATE, denied */
}

static DWORD WINAPI check_late_elevation(void *process)
{
    return deny_late_elevation(process) ? 0 : 1;
}

static int stream_child(int argc, WCHAR **argv)
{
    if (argc != 5 || lstrcmpW(argv[4], quoted_argument)) return 10;
    WCHAR cwd[MAX_PATH];
    DWORD len = GetCurrentDirectoryW(ELEMENTS(cwd), cwd);
    if (!len || len >= ELEMENTS(cwd)) return 11;
    if (len > 3 && cwd[len - 1] == L'\\') cwd[len - 1] = 0;
    if (lstrcmpiW(cwd, argv[3])) return 12;
    DWORD roster[8];
    if (GetConsoleProcessList(roster, ELEMENTS(roster)) != 1 || roster[0] != GetCurrentProcessId())
        return 13;

    /* Exceed the kernel output ring so a real Terminal stream reader must run. */
    char block[4096];
    memset(block, 'x', sizeof(block));
    block[sizeof(block) - 1] = '\n';
    for (int i = 0; i < 24; ++i) {
        DWORD written;
        if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), block, sizeof(block), &written, NULL) ||
            written != sizeof(block)) return 14;
    }

    PROCESS_INFORMATION nested = {0};
    if (!start(0, L"--inherited", NULL, NULL, &nested)) return 15;
    BOOL denied = deny_late_elevation(nested.hProcess);
    DWORD code = 1;
    if (denied && WaitForSingleObject(nested.hProcess, 5000) == WAIT_OBJECT_0)
        GetExitCodeProcess(nested.hProcess, &code);
    else
        TerminateProcess(nested.hProcess, 1);
    CloseHandle(nested.hThread);
    CloseHandle(nested.hProcess);
    if (!denied || code) return 16;

    DWORD written;
    HANDLE report = (HANDLE)(ULONG_PTR)wcstoul(argv[2], NULL, 10);
    if (!WriteFile(report, &ready_marker, sizeof(ready_marker), &written, NULL) ||
        written != sizeof(ready_marker)) return 17;
    CloseHandle(report);
    Sleep(INFINITE);                       /* the test closes this client's console host */
    return 18;
}

static HANDLE find_terminal_host(void)
{
    for (int poll = 0; poll < 160; ++poll) {
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return NULL;
        PROCESSENTRY32W entry = {.dwSize = sizeof(entry)};
        HANDLE host = NULL;
        if (Process32FirstW(snapshot, &entry)) do {
            if (entry.th32ParentProcessID == GetCurrentProcessId() &&
                !lstrcmpiW(entry.szExeFile, L"terminal.exe")) {
                host = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, entry.th32ProcessID);
                if (host && WaitForSingleObject(host, 0) == WAIT_OBJECT_0) {
                    CloseHandle(host);
                    host = NULL;
                }
                if (host) break;
            }
        } while (Process32NextW(snapshot, &entry));
        CloseHandle(snapshot);
        if (host) return host;
        Sleep(25);
    }
    return NULL;
}

static BOOL wait_for_report(HANDLE read, HANDLE client)
{
    for (int poll = 0; poll < 400; ++poll) {
        DWORD available, got, report;
        if (!PeekNamedPipe(read, NULL, 0, NULL, &available, NULL)) return FALSE;
        if (available >= sizeof(report))
            return ReadFile(read, &report, sizeof(report), &got, NULL) && got == sizeof(report) &&
                   report == ready_marker;
        if (WaitForSingleObject(client, 0) == WAIT_OBJECT_0) return FALSE;
        Sleep(25);
    }
    return FALSE;
}

static BOOL stream_test(LPCWSTR cwd)
{
    SECURITY_ATTRIBUTES attributes = {.nLength = sizeof(attributes), .bInheritHandle = TRUE};
    HANDLE read, write;
    if (!CreatePipe(&read, &write, &attributes, 0)) return FALSE;
    PROCESS_INFORMATION client = {0};
    BOOL started = start(CREATE_NEW_CONSOLE, L"--stream", cwd, write, &client);
    CloseHandle(write);
    HANDLE host = started ? find_terminal_host() : NULL;
    BOOL ok = host && same_process_information(&client) && wait_for_report(read, client.hProcess);
    HANDLE guard = ok ? CreateThread(NULL, 0, check_late_elevation, client.hProcess, 0, NULL) : NULL;
    DWORD status = 1;
    ok = guard && WaitForSingleObject(guard, 5000) == WAIT_OBJECT_0 && GetExitCodeThread(guard, &status) && status == 0;
    if (guard) CloseHandle(guard);
    if (host) {
        BOOL stopped = TerminateProcess(host, 1) && WaitForSingleObject(host, 5000) == WAIT_OBJECT_0 &&
                       WaitForSingleObject(client.hProcess, 5000) == WAIT_OBJECT_0;
        ok = ok && stopped;
        CloseHandle(host);
    }
    CloseHandle(read);
    if (started) {
        if (!ok) TerminateProcess(client.hProcess, 1);
        CloseHandle(client.hThread);
        CloseHandle(client.hProcess);
    }
    return ok;
}

static BOOL exit_test(LPCWSTR cwd)
{
    PROCESS_INFORMATION client = {0};
    if (!start(CREATE_NEW_CONSOLE, L"--brief", cwd, NULL, &client)) return FALSE;
    HANDLE host = find_terminal_host();
    DWORD code = 0;
    BOOL ok = host && same_process_information(&client) &&
              WaitForSingleObject(client.hProcess, 7000) == WAIT_OBJECT_0 &&
              GetExitCodeProcess(client.hProcess, &code) && code == 37 &&
              WaitForSingleObject(host, 5000) == WAIT_OBJECT_0;
    if (!ok) {
        TerminateProcess(client.hProcess, 1);
        if (host) TerminateProcess(host, 1);
    }
    if (host) CloseHandle(host);
    CloseHandle(client.hThread);
    CloseHandle(client.hProcess);
    return ok;
}

int main(void)
{
    if (!GetModuleFileNameW(NULL, self, ELEMENTS(self))) return 1;
    int argc;
    LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!args) return 1;
    if (argc > 1 && !lstrcmpW(args[1], L"--stream")) return stream_child(argc, args);
    if (argc > 1 && !lstrcmpW(args[1], L"--inherited")) {
        DWORD roster[8];
        DWORD count = GetConsoleProcessList(roster, ELEMENTS(roster));
        if (count != 2) return 1;
        Sleep(1500);                         /* the owner attempts the late elevation while we are alive */
        return 0;
    }
    if (argc > 1 && !lstrcmpW(args[1], L"--brief")) { puts("brief console"); Sleep(1500); return 37; }
    LocalFree(args);
    WCHAR cwd[MAX_PATH];
    DWORD len = GetTempPathW(ELEMENTS(cwd), cwd);
    if (!len || len >= ELEMENTS(cwd) - 30) return 1;
    swprintf(cwd + len, ELEMENTS(cwd) - len, L"M7 console %lu", GetCurrentProcessId());
    if (!CreateDirectoryW(cwd, NULL)) return 1;
    BOOL streamed = stream_test(cwd), exited = streamed && exit_test(cwd);
    RemoveDirectoryW(cwd);
    const char *result = streamed && exited ? "WM-CONSOLE-HOST PASS\n" :
                         streamed ? "WM-CONSOLE-HOST FAIL: normal child exit\n" :
                                    "WM-CONSOLE-HOST FAIL: child/host isolation or elevation guard\n";
    fputs(result, stdout);
    OutputDebugStringA(result);
    return streamed && exited ? 0 : 1;
}
