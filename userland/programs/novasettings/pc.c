/*
 * pc.c — facts about this PC that Settings' About page and nova.exe's
 * sysinfo and uptime both show
 */
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <string.h>
#include "pc.h"

void SysCpuName(char *out, int cap)
{
    int r[4];
    char brand[49];
    __cpuid(r, (int)0x80000000);
    if ((unsigned)r[0] < 0x80000004u) { snprintf(out, (size_t)cap, "x86-64 processor"); return; }
    for (int i = 0; i < 3; i++) {
        __cpuid(r, (int)(0x80000002u + (unsigned)i));
        memcpy(brand + i * 16, r, 16);
    }
    brand[48] = 0;
    const char *p = brand;
    while (*p == ' ') p++;                      /* (padded on the left) */
    snprintf(out, (size_t)cap, "%s", p);
}

void SysUptime(char *out, int cap)
{
    unsigned long long s = GetTickCount64() / 1000;
    unsigned h = (unsigned)(s / 3600), m = (unsigned)(s / 60 % 60), sec = (unsigned)(s % 60);
    if (h) snprintf(out, (size_t)cap, "%uh %02um %02us", h, m, sec);
    else   snprintf(out, (size_t)cap, "%um %02us", m, sec);
}

void SysMemory(unsigned long long *total, unsigned long long *used)
{
    MEMORYSTATUSEX m;
    memset(&m, 0, sizeof(m));
    m.dwLength = sizeof(m);
    GlobalMemoryStatusEx(&m);
    *total = m.ullTotalPhys;
    *used = m.ullTotalPhys - m.ullAvailPhys;
}
