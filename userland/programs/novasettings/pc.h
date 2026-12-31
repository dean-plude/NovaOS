/* pc.h — facts about this PC, for Settings and nova.exe (pc.c) */
#pragma once
void SysCpuName(char *out, int cap);
void SysUptime(char *out, int cap);            /* "1h 02m 05s" */
void SysMemory(unsigned long long *total, unsigned long long *used);   /* bytes */
