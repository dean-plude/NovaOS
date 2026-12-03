/* Process inventory for the Win32 command interpreter and standalone Terminal. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define TH32CS_SNAPPROCESS 0x00000002
#define PROCESS_QUERY_INFORMATION 0x0400
#define PROCESS_VM_READ 0x0010

typedef struct {
    DWORD dwSize, cntUsage, th32ProcessID;
    ULONG_PTR th32DefaultHeapID;
    DWORD th32ModuleID, cntThreads, th32ParentProcessID;
    LONG pcPriClassBase;
    DWORD dwFlags;
    WCHAR szExeFile[MAX_PATH];
} PROCESSENTRY32W;

typedef struct {
    DWORD cb, PageFaultCount;
    SIZE_T PeakWorkingSetSize, WorkingSetSize;
    SIZE_T QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage;
    SIZE_T QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage;
    SIZE_T PagefileUsage, PeakPagefileUsage;
} PROCESS_MEMORY_COUNTERS;

HANDLE WINAPI CreateToolhelp32Snapshot(DWORD flags, DWORD pid);
BOOL WINAPI Process32FirstW(HANDLE snapshot, PROCESSENTRY32W *process);
BOOL WINAPI Process32NextW(HANDLE snapshot, PROCESSENTRY32W *process);
BOOL WINAPI K32GetProcessMemoryInfo(HANDLE process, PROCESS_MEMORY_COUNTERS *memory, DWORD size);

static void print_process(const PROCESSENTRY32W *process)
{
    HANDLE handle = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE,
                                process->th32ProcessID);
    PROCESS_MEMORY_COUNTERS memory = { .cb = sizeof(memory) };
    BOOL available = handle && K32GetProcessMemoryInfo(handle, &memory, sizeof(memory));
    if (handle) CloseHandle(handle);

    WCHAR name[26];
    lstrcpynW(name, process->szExeFile, ARRAYSIZE(name));
    char utf8[4 * ARRAYSIZE(name)];
    if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof(utf8), NULL, NULL))
        strcpy(utf8, "?");
    printf("%-26s%8lu ", utf8, process->th32ProcessID);
    if (available) printf("%9llu K\n", (unsigned long long)memory.WorkingSetSize / 1024);
    else puts("       N/A");
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        if (!strcmp(argv[1], "/?")) {
            puts("TASKLIST\nDisplays active processes and their memory usage.");
            return 0;
        }
        fprintf(stderr, "Usage: TASKLIST\n");
        return 1;
    }
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "ERROR: Could not list processes (%lu).\n", GetLastError());
        return 1;
    }
    PROCESSENTRY32W process = { .dwSize = sizeof(process) };
    puts("Image Name                     PID   Mem Usage");
    puts("========================= ======== ============");
    for (BOOL ok = Process32FirstW(snapshot, &process); ok; ok = Process32NextW(snapshot, &process))
        print_process(&process);
    DWORD status = GetLastError();
    CloseHandle(snapshot);
    if (status == ERROR_NO_MORE_FILES) return 0;
    fprintf(stderr, "ERROR: Could not finish listing processes (%lu).\n", status);
    return 1;
}
