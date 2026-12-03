#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>

static DWORD find_process(const char *name)
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32 info = { .dwSize = sizeof(info) };
    DWORD pid = 0;
    for (BOOL next = Process32First(snapshot, &info); next; next = Process32Next(snapshot, &info)) {
        if (lstrcmpiA(info.szExeFile, name) == 0) {
            pid = info.th32ProcessID;
            break;
        }
    }
    CloseHandle(snapshot);
    return pid;
}

static DWORD wait_for_process(const char *name, DWORD previous)
{
    for (int poll = 0; poll < 150; ++poll) {
        DWORD pid = find_process(name);
        if (pid && pid != previous) return pid;
        Sleep(100);
    }
    return 0;
}

static DWORD wait_for_shell(DWORD previous)
{
    for (int poll = 0; poll < 150; ++poll) {
        DWORD pid = 0;
        HWND shell = GetShellWindow();
        if (shell && GetWindowThreadProcessId(shell, &pid) && pid != previous &&
            pid == find_process("explorer.exe")) return pid;
        Sleep(100);
    }
    return 0;
}

static HANDLE launch(char *path)
{
    STARTUPINFOA startup = { .cb = sizeof(startup) };
    PROCESS_INFORMATION process;
    if (!CreateProcessA(NULL, path, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process))
        return NULL;
    CloseHandle(process.hThread);
    return process.hProcess;
}

static BOOL alive(HANDLE process)
{
    return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
}

static BOOL terminate(HANDLE process)
{
    return alive(process) && TerminateProcess(process, 1) &&
           WaitForSingleObject(process, 10000) == WAIT_OBJECT_0;
}

static BOOL distinct_address_spaces(HANDLE a, HANDLE b)
{
    const DWORD first = 0x71ec1832, second = 0xd3b57e10;
    DWORD read_a = 0, read_b = 0;
    SIZE_T count;
    LPVOID address = VirtualAllocEx(a, NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!address) return FALSE;
    LPVOID other = VirtualAllocEx(b, address, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    BOOL distinct = other == address &&
        WriteProcessMemory(a, address, &first, sizeof(first), &count) && count == sizeof(first) &&
        WriteProcessMemory(b, other, &second, sizeof(second), &count) && count == sizeof(second) &&
        ReadProcessMemory(a, address, &read_a, sizeof(read_a), &count) && count == sizeof(read_a) &&
        ReadProcessMemory(b, other, &read_b, sizeof(read_b), &count) && count == sizeof(read_b) &&
        read_a == first && read_b == second;
    if (other) VirtualFreeEx(b, other, 0, MEM_RELEASE);
    VirtualFreeEx(a, address, 0, MEM_RELEASE);
    return distinct;
}

#define REQUIRE(condition) do { \
    if (!(condition)) { \
        printf("wm-isolation: FAIL %s (Win32 error %lu)\n", #condition, GetLastError()); \
        goto done; \
    } \
} while (0)

int main(void)
{
    const DWORD stop_access = PROCESS_TERMINATE | SYNCHRONIZE;
    const char *names[] = { "notepad.exe", "photos.exe", "settings.exe" };
    char paths[][64] = {
        "C:\\Windows\\System32\\notepad.exe",
        "C:\\Windows\\System32\\photos.exe",
        "C:\\Windows\\System32\\settings.exe",
    };
    HANDLE apps[3] = { NULL }, shell = NULL, compositor = NULL;
    DWORD ids[3], shell_pid, compositor_pid;
    int result = 1;

    setvbuf(stdout, NULL, _IONBF, 0);
    shell_pid = wait_for_shell(0);
    REQUIRE(shell_pid);
    compositor_pid = wait_for_process("nova-wm.exe", 0);
    REQUIRE(compositor_pid && compositor_pid != shell_pid);
    shell = OpenProcess(stop_access, FALSE, shell_pid);
    compositor = OpenProcess(stop_access, FALSE, compositor_pid);
    REQUIRE(alive(shell) && alive(compositor));

    for (int i = 0; i < 3; ++i) {
        apps[i] = launch(paths[i]);
        REQUIRE(alive(apps[i]));
        ids[i] = GetProcessId(apps[i]);
        REQUIRE(ids[i] && ids[i] != shell_pid && ids[i] != compositor_pid);
        REQUIRE(wait_for_process(names[i], 0) == ids[i]);
        for (int j = 0; j < i; ++j) REQUIRE(ids[i] != ids[j]);
    }
    REQUIRE(distinct_address_spaces(apps[0], apps[1]));
    puts("wm-isolation: PASS native PIDs and separate address spaces");

    REQUIRE(terminate(shell));
    DWORD replacement_shell = wait_for_shell(shell_pid);
    REQUIRE(replacement_shell && alive(compositor));
    for (int i = 0; i < 3; ++i) REQUIRE(alive(apps[i]));
    printf("wm-isolation: PASS Explorer %lu restarted as %lu\n", shell_pid, replacement_shell);
    CloseHandle(shell);
    shell = OpenProcess(stop_access, FALSE, replacement_shell);
    REQUIRE(alive(shell));

    REQUIRE(terminate(compositor));
    DWORD replacement_compositor = wait_for_process("nova-wm.exe", compositor_pid);
    REQUIRE(replacement_compositor && alive(shell));
    for (int i = 0; i < 3; ++i) REQUIRE(alive(apps[i]));
    printf("wm-isolation: PASS compositor %lu restarted as %lu\n",
           compositor_pid, replacement_compositor);
    CloseHandle(compositor);
    compositor = OpenProcess(stop_access, FALSE, replacement_compositor);
    REQUIRE(alive(compositor));

    for (int i = 0; i < 3; ++i) {
        REQUIRE(terminate(apps[i]));
        REQUIRE(alive(shell) && alive(compositor));
        for (int j = i + 1; j < 3; ++j) REQUIRE(alive(apps[j]));
        printf("wm-isolation: PASS termination of %s preserved shell and compositor\n", names[i]);
    }
    puts("wm-isolation: PASS process lifetime");
    result = 0;
done:
    for (int i = 0; i < 3; ++i) {
        if (apps[i]) {
            if (alive(apps[i])) TerminateProcess(apps[i], 1);
            CloseHandle(apps[i]);
        }
    }
    if (shell) CloseHandle(shell);
    if (compositor) CloseHandle(compositor);
    return result;
}
