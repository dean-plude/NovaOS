#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if defined(NOVA_NATIVE_SHELL_REPLAY) || defined(NOVA_NATIVE_PROCESS_REPLAY)
static void trace(const char *format, ...)
{
    char line[256];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    OutputDebugStringA(line);
}
#define printf(...) trace(__VA_ARGS__)
#define puts(text) trace("%s\n", text)

static BOOL CALLBACK another_process_window(HWND window, LPARAM target)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    return pid != (DWORD)target || !IsWindowVisible(window);
}

static BOOL wait_for_window(DWORD pid)
{
    for (int poll = 0; poll < 100; ++poll) {
        if (!EnumWindows(another_process_window, pid)) return TRUE;
        Sleep(100);
    }
    return FALSE;
}
#endif

static DWORD find_process(const char *name)
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    WCHAR image[MAX_PATH];
    int count = MultiByteToWideChar(CP_ACP, 0, name, -1, image, MAX_PATH);
    PROCESSENTRY32W info = { .dwSize = sizeof(info) };
    DWORD pid = 0;
    for (BOOL next = count && Process32FirstW(snapshot, &info); next;
         next = Process32NextW(snapshot, &info)) {
        if (lstrcmpiW(info.szExeFile, image) == 0) {
            pid = info.th32ProcessID;
            break;
        }
    }
    CloseHandle(snapshot);
    return pid;
}

static DWORD wait_for_process(const char *name, DWORD previous)
{
    for (int poll = 0; poll < 600; ++poll) {
        DWORD pid = find_process(name);
        if (pid && pid != previous) return pid;
        Sleep(100);
    }
    return 0;
}

static DWORD wait_for_shell(const char *image, DWORD previous)
{
    for (int poll = 0; poll < 600; ++poll) {
        DWORD pid = 0;
        HWND shell = GetShellWindow();
        if (shell && GetWindowThreadProcessId(shell, &pid) && pid != previous &&
            pid == find_process(image)) return pid;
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

static BOOL select_shell(const char *image)
{
    HKEY key;
    LONG status = RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\NovaOS\\Desktop",
                                  0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL);
    if (status != ERROR_SUCCESS) {
        SetLastError((DWORD)status);
        return FALSE;
    }
    status = RegSetValueExA(key, "Shell", 0, REG_SZ, (const BYTE *)image,
                            (DWORD)strlen(image) + 1);
    RegCloseKey(key);
    SetLastError((DWORD)status);
    return status == ERROR_SUCCESS;
}

static int switch_shell(void)
{
    DWORD explorer = wait_for_shell("explorer.exe", 0);
    DWORD compositor = wait_for_process("nova-wm.exe", 0);
    HANDLE shell = NULL, app = NULL, shell_free_app = NULL;
    int result = 1;
    printf("wm-isolation: initial Explorer PID %lu, compositor PID %lu\n", explorer, compositor);
    REQUIRE(explorer);
    REQUIRE(compositor);
#ifndef NOVA_NATIVE_SHELL_REPLAY
    puts("wm-isolation: hide the transitional Terminal window");
    Sleep(2500);
#endif
#ifdef NOVA_INSTALLED_SHELL_REPLAY
    REQUIRE(select_shell("C:\\Programs\\..\\Windows\\System32\\testshell.exe"));
    Sleep(1500);
    REQUIRE(find_process("explorer.exe") == explorer && !find_process("testshell.exe"));
    REQUIRE(select_shell("C:\\Programs\\Alternative Shell\\testshell.exe"));
#else
    REQUIRE(select_shell("testshell.exe"));
#endif
    DWORD replacement = wait_for_shell("testshell.exe", explorer);
    REQUIRE(replacement && find_process("nova-wm.exe") == compositor);
    shell = OpenProcess(SYNCHRONIZE, FALSE, replacement);
    REQUIRE(alive(shell));
    puts("wm-isolation: alternate launcher ready");

    DWORD client = wait_for_process("winhello.exe", 0);
    REQUIRE(client && client != replacement);
    app = OpenProcess(SYNCHRONIZE, FALSE, client);
    REQUIRE(alive(app));
    puts("wm-isolation: alternate client ready");

    REQUIRE(WaitForSingleObject(shell, 60000) == WAIT_OBJECT_0);
    REQUIRE(alive(app) && find_process("nova-wm.exe") == compositor);
    REQUIRE(select_shell(""));
    for (int poll = 0; poll < 600 && find_process("testshell.exe"); ++poll) Sleep(100);
    REQUIRE(!GetShellWindow() && !find_process("testshell.exe"));
    REQUIRE(!find_process("explorer.exe"));
    char client_path[] = "C:\\Windows\\System32\\fileexplorer.exe";
    shell_free_app = launch(client_path);
    REQUIRE(alive(shell_free_app) && GetProcessId(shell_free_app) != client);
    REQUIRE(wait_for_process("fileexplorer.exe", 0) == GetProcessId(shell_free_app));
    REQUIRE(!GetShellWindow() && find_process("nova-wm.exe") == compositor);
#ifdef NOVA_NATIVE_SHELL_REPLAY
    REQUIRE(wait_for_window(GetProcessId(shell_free_app)));
#endif
    puts("wm-isolation: PASS File Explorer launch without a shell");
#ifdef NOVA_NATIVE_SHELL_REPLAY
    Sleep(3000);
#endif
    REQUIRE(select_shell("explorer.exe"));
    REQUIRE(wait_for_shell("explorer.exe", explorer));
    REQUIRE(alive(app) && find_process("nova-wm.exe") == compositor);
    puts("wm-isolation: PASS shell replacement");
    result = 0;
done:
    if (result) select_shell("explorer.exe");
    if (shell) CloseHandle(shell);
    if (app) CloseHandle(app);
    if (shell_free_app) {
        if (alive(shell_free_app)) TerminateProcess(shell_free_app, 1);
        CloseHandle(shell_free_app);
    }
    return result;
}

int main(int argc, char **argv)
{
    const char *names[] = { "notepad.exe", "photos.exe", "settings.exe" };
    char paths[][64] = {
        "C:\\Windows\\System32\\notepad.exe",
        "C:\\Windows\\System32\\photos.exe",
        "C:\\Windows\\System32\\settings.exe",
    };
    HANDLE apps[3] = { NULL };
    DWORD ids[3], shell_pid, compositor_pid;
    int result = 1;

    setvbuf(stdout, NULL, _IONBF, 0);
#ifdef NOVA_NATIVE_SHELL_REPLAY
    return switch_shell();
#endif
    if (argc == 2 && !strcmp(argv[1], "--switch-shell")) return switch_shell();
    shell_pid = wait_for_shell("explorer.exe", 0);
    REQUIRE(shell_pid);
    compositor_pid = wait_for_process("nova-wm.exe", 0);
    REQUIRE(compositor_pid && compositor_pid != shell_pid);

    for (int i = 0; i < 3; ++i) {
        apps[i] = launch(paths[i]);
        REQUIRE(alive(apps[i]));
        ids[i] = GetProcessId(apps[i]);
        REQUIRE(ids[i] && ids[i] != shell_pid && ids[i] != compositor_pid);
        REQUIRE(wait_for_process(names[i], 0) == ids[i]);
#ifdef NOVA_NATIVE_PROCESS_REPLAY
        REQUIRE(wait_for_window(ids[i]));
#endif
        for (int j = 0; j < i; ++j) REQUIRE(ids[i] != ids[j]);
    }
    REQUIRE(distinct_address_spaces(apps[0], apps[1]));
    puts("wm-isolation: PASS native PIDs and separate address spaces");

#ifdef NOVA_NATIVE_PROCESS_REPLAY
    HANDLE shell = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, shell_pid);
    BOOL shell_stopped = terminate(shell);
    if (shell) CloseHandle(shell);
    REQUIRE(shell_stopped);
#else
    printf("wm-isolation: terminate Explorer PID %lu\n", shell_pid);
    fflush(stdout);
#endif
    DWORD replacement_shell = wait_for_shell("explorer.exe", shell_pid);
    REQUIRE(replacement_shell && find_process("nova-wm.exe") == compositor_pid);
    for (int i = 0; i < 3; ++i) REQUIRE(alive(apps[i]));
    printf("wm-isolation: PASS Explorer %lu restarted as %lu\n", shell_pid, replacement_shell);

#ifdef NOVA_NATIVE_PROCESS_REPLAY
    HANDLE wm = OpenProcess(PROCESS_TERMINATE, FALSE, compositor_pid);
    if (wm) CloseHandle(wm);
    REQUIRE(!wm && GetLastError() == ERROR_ACCESS_DENIED);
    printf("wm-isolation: expire compositor watchdog PID %lu\n", compositor_pid);
#else
    printf("wm-isolation: terminate compositor PID %lu\n", compositor_pid);
    fflush(stdout);
#endif
    DWORD replacement_compositor = wait_for_process("nova-wm.exe", compositor_pid);
    REQUIRE(replacement_compositor && find_process("explorer.exe") == replacement_shell);
    for (int i = 0; i < 3; ++i) {
        REQUIRE(alive(apps[i]));
#ifdef NOVA_NATIVE_PROCESS_REPLAY
        REQUIRE(wait_for_window(ids[i]));
#endif
    }
    printf("wm-isolation: PASS compositor %lu restarted as %lu\n",
           compositor_pid, replacement_compositor);
    fflush(stdout);
    /* Keep the existing client windows alive while the host checks the new frame. */
    Sleep(8000);

    for (int i = 0; i < 3; ++i) {
        REQUIRE(terminate(apps[i]));
        REQUIRE(find_process("explorer.exe") == replacement_shell);
        REQUIRE(find_process("nova-wm.exe") == replacement_compositor);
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
    return result;
}
