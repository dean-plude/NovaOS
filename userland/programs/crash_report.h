#pragma once

#define CRASH_REPORT_DIR "C:\\NovaOS\\Crashes\\"

/* A PID is scoped to the current launch. Discard reports from earlier boots
 * where the same PID happened to be used. FAT timestamps have 2 s granularity. */
static BOOL newest_crash_report(DWORD pid, const FILETIME *launch, WIN32_FIND_DATAA *result)
{
    char pattern[MAX_PATH] = CRASH_REPORT_DIR "*";
    if (pid) snprintf(pattern, sizeof(pattern), CRASH_REPORT_DIR "*-%lu.txt", (unsigned long)pid);
    WIN32_FIND_DATAA item;
    HANDLE search = FindFirstFileA(pattern, &item);
    if (search == INVALID_HANDLE_VALUE) return FALSE;
    BOOL found = FALSE;
    do {
        if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (launch) {
            ULONGLONG started = ((ULONGLONG)launch->dwHighDateTime << 32) | launch->dwLowDateTime;
            ULONGLONG written = ((ULONGLONG)item.ftLastWriteTime.dwHighDateTime << 32) |
                                item.ftLastWriteTime.dwLowDateTime;
            if (written + 20000000 < started) continue;
        }
        LONG order = found ? CompareFileTime(&item.ftLastWriteTime, &result->ftLastWriteTime) : 1;
        if (order > 0 || (!order && strcmp(item.cFileName, result->cFileName) > 0)) {
            *result = item;
            found = TRUE;
        }
    } while (FindNextFileA(search, &item));
    FindClose(search);
    return found;
}
