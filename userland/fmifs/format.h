/*
 * format.h — between fmifs.dll's Windows half (fmifs.c) and the half that is
 * built with the kernel's file system code (format.c), whose types are not
 * Windows' (types both have)
 */
#pragma once

#include <stdbool.h>

#define FORMAT_SECTOR   512
#define FORMAT_NTFS_MIN ((32ull << 20) / FORMAT_SECTOR)      /* the smallest volumes, in sectors */
#define FORMAT_FAT_MIN  ((34ull << 20) / FORMAT_SECTOR)

/* Write a new, empty file system on the volume of @sectors that starts at
 * sector @lba of its disk; @name is for the log.  @volume is VolumeWrite's */
bool FormatVolume(void *volume, const char *name, bool ntfs, const char *label, unsigned long long lba,
                  unsigned long long sectors, unsigned long long serial);

/* fmifs.c: @count sectors at sector @at of the volume; and the disk's cache */
bool VolumeWrite(void *volume, unsigned long long at, unsigned int count, const void *buf);
bool VolumeFlush(void *volume);
unsigned long long FileTimeNow(void);
