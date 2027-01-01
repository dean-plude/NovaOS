/*
 * host.h — setuphost.exe's two halves
 *
 * disk.c is a Windows program (windows.h): the disks through
 * \\.\PhysicalDriveN, the kernel's questions, the firmware's variables and
 * drive C:'s files.  list.c, install.c and shrink.c are built with the
 * kernel's own FAT, NTFS and partition code (kernel/fs/), whose types do
 * not go with windows.h.  Plain C between them.
 */
#pragma once

#include <novasetup.h>

/* ---- disk.c ---- */
void HostLog(const char *line);

/* Disk @i (\\.\PhysicalDriveN), or false.  *@handle, unless NULL, is for the
 * calls below: @write opens it for HostTake */
bool HostDisk(int i, SetupDiskInfo *info, bool write, void **handle);
void HostClose(void *handle);
bool HostRead(void *handle, unsigned long long lba, unsigned int sectors, void *buf);
bool HostWrite(void *handle, unsigned long long lba, unsigned int sectors, const void *buf);
bool HostFlush(void *handle);
bool HostTake(void *handle, unsigned int how);                   /* SETUP_TAKE, SETUP_TAKE_ALL, SETUP_GIVE */
/* Drive C: is saved to the volume at @lba from now on, with all it holds */
bool HostAdoptC(void *handle, unsigned long long lba);

bool HostMedia(SetupMedia *m);
/* The media's kernel or @loader, whole, into @buf */
bool HostReadMedia(bool loader, void *buf, unsigned long long size);
/* File @i beside the kernel: its path (260), false past the last */
bool HostMediaFile(unsigned int i, char *path);
/* All of a file of drive C: (HostFree it); NULL if it is not there */
void *HostReadFile(const char *path, unsigned int *size);
void HostFree(void *p);

/* The firmware's global variables: 0, HOST_NO_VARIABLE, or an NTSTATUS */
#define HOST_NO_VARIABLE 0xC0000100u
bool HostFirmware(void);
unsigned int HostGetVariable(const char *name, void *buf, unsigned int *size);
unsigned int HostSetVariable(const char *name, const void *buf, unsigned int size);

void HostRandom(void *buf, unsigned int n);
/* The time as a FILETIME */
unsigned long long HostNow(void);

/* ---- list.c, install.c ---- */
void SetupInit(void);
unsigned long long SetupBesideBytes(void);
int  SetupListDisks(SetupDisk *out, int max);
/* What @q asks can start (or SetupGetStatus says why not); SetupRun then
 * does it, on the thread that calls it */
bool SetupPrepare(const SetupQuestion *q);
void SetupRun(void);
void SetupGetStatus(SetupStatus *out);
