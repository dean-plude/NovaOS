/* Browse NovaOS crash reports with ordinary Win32 file access. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "crash_report.h"

int main(int argc, char **argv)
{
    if (argc == 2 && !_stricmp(argv[1], "last")) {
        WIN32_FIND_DATAA newest;
        if (!newest_crash_report(0, NULL, &newest)) {
            puts("There are no crash reports.");
            return 0;
        }
        char path[MAX_PATH + sizeof(CRASH_REPORT_DIR)];
        snprintf(path, sizeof(path), CRASH_REPORT_DIR "%s", newest.cFileName);
        FILE *report = fopen(path, "rb");
        if (!report) {
            fprintf(stderr, "Could not read %s\n", path);
            return 1;
        }
        printf("%s:\n", path);
        char buf[4096];
        size_t count;
        while ((count = fread(buf, 1, sizeof(buf), report))) {
            if (fwrite(buf, 1, count, stdout) != count) break;
        }
        int failed = ferror(report) || ferror(stdout);
        fclose(report);
        return failed;
    }
    if (argc != 1) {
        fputs("Usage: crashes [last]\n", stderr);
        return 2;
    }
    WIN32_FIND_DATAA item;
    HANDLE search = FindFirstFileA(CRASH_REPORT_DIR "*", &item);
    unsigned count = 0;
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            ULONGLONG size = ((ULONGLONG)item.nFileSizeHigh << 32) | item.nFileSizeLow;
            printf("  %s  (%llu bytes)\n", item.cFileName, size);
            ++count;
        } while (FindNextFileA(search, &item));
        FindClose(search);
    }
    if (!count) puts("There are no crash reports.");
    else {
        printf("%u crash report%s in C:\\NovaOS\\Crashes.\n", count, count == 1 ? "" : "s");
        puts("'crashes last' shows the newest; attach the file to an issue when reporting a bug.");
    }
    return 0;
}
