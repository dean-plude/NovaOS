/*
 * kernfs.c — what the kernel's file system code expects of the kernel
 * (mm/vmm.h, ke/printf.h, hal/rtc.h): memory, the log, the clock.  For
 * fmifs.dll and setuphost.exe, which are built with kernel/fs/'s FAT and
 * NTFS code
 */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *kmalloc(size_t n) { return malloc(n ? n : 1); }
void *kzalloc(size_t n) { return calloc(1, n ? n : 1); }
void  kfree(void *p)    { free(p); }

void kprintf(const char *fmt, ...)
{
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    OutputDebugStringA(line);
}

int ksnprintf(char *buf, size_t n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

typedef struct { unsigned char second, minute, hour, day, month; unsigned short year; } RtcTime;   /* (hal/rtc.h) */
void rtc_read(RtcTime *t)
{
    SYSTEMTIME s;
    GetLocalTime(&s);
    *t = (RtcTime){ (BYTE)s.wSecond, (BYTE)s.wMinute, (BYTE)s.wHour, (BYTE)s.wDay, (BYTE)s.wMonth, s.wYear };
}
