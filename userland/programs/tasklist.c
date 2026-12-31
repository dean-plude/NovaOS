/*
 * tasklist.exe: the programs that are running
 *
 *   tasklist            each one's name, process id and memory
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    DWORD dwSize, cntUsage, th32ProcessID; ULONG_PTR th32DefaultHeapID; DWORD th32ModuleID, cntThreads,
    th32ParentProcessID; LONG pcPriClassBase; DWORD dwFlags; CHAR szExeFile[MAX_PATH];
} PE32;
HANDLE WINAPI CreateToolhelp32Snapshot(DWORD flags, DWORD pid);
BOOL WINAPI Process32First(HANDLE h, LPVOID pe);
BOOL WINAPI Process32Next(HANDLE h, LPVOID pe);

typedef struct {
    DWORD cb, PageFaultCount; SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
    QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage;
} PROCESS_MEMORY_COUNTERS;
BOOL WINAPI K32GetProcessMemoryInfo(HANDLE process, PROCESS_MEMORY_COUNTERS *c, DWORD cb);

int main(int argc, char **argv)
{
    if (argc > 1) {
        puts("Usage: tasklist");
        return strcmp(argv[1], "/?") ? 1 : 0;
    }
    HANDLE snap = CreateToolhelp32Snapshot(2 /* TH32CS_SNAPPROCESS */, 0);
    PE32 pe;
    pe.dwSize = sizeof(pe);
    if (snap == INVALID_HANDLE_VALUE || !Process32First(snap, &pe)) {
        fprintf(stderr, "ERROR: The list of processes could not be read (%lu).\n", GetLastError());
        return 1;
    }
    puts("Image Name                     PID   Mem Usage");
    puts("========================= ======== ============");
    do {
        char mem[24] = "N/A";
        PROCESS_MEMORY_COUNTERS m;
        HANDLE h = pe.th32ProcessID ? OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pe.th32ProcessID) : NULL;
        if (h) {
            if (K32GetProcessMemoryInfo(h, &m, sizeof(m))) snprintf(mem, sizeof(mem), "%lu K", (unsigned long)(m.WorkingSetSize / 1024));
            CloseHandle(h);
        }
        printf("%-25.25s %8lu %12s\n", pe.szExeFile, pe.th32ProcessID, mem);
    } while (Process32Next(snap, &pe));
    CloseHandle(snap);
    return 0;
}
