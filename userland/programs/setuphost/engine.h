/*
 * engine.h — inside setuphost.exe's half that is built with the kernel's
 * file system code (host.h)
 */
#pragma once

#include "../../../kernel/fs/block.h"
#include "../../../kernel/fs/fat.h"
#include "../../../kernel/fs/ntfs.h"
#include "../../../kernel/fs/partition.h"
#include "../../../kernel/fs/volumes.h"
#include "../../../kernel/ke/printf.h"
#include "../../../kernel/lib/string.h"
#include "../../../kernel/mm/vmm.h"
#include "../../fmifs/ntfs_format.h"
#include "host.h"

#define MIB_SECTORS 2048ull
static inline UINT64 align_up(UINT64 v)   { return (v + MIB_SECTORS - 1) & ~(MIB_SECTORS - 1); }
static inline UINT64 align_down(UINT64 v) { return v & ~(MIB_SECTORS - 1); }

/* list.c: disk @i as a block device, and what else is known of it */
typedef struct { BlockDev dev; SetupDiskInfo info; } Disk;
bool DiskOpen(int i, bool write, Disk *d);
void DiskClose(Disk *d);
/* @l's partitions and free spaces into @s, and its largest free space */
void MapDisk(SetupDisk *s, BlockDev *d, const DiskLayout *l);
/* The NTFS volume to shrink for room, into @s (or why none can) */
void ShrinkPlan(SetupDisk *s, BlockDev *d, const DiskLayout *l);
UINT64 SetupEspSectors(UINT64 kernel_size, UINT64 loader_size, UINT64 files_size);

/* shrink.c */
/* Shrinking (Setup making room beside Windows; docs/design/installer.md).
 * NtfsShrinkLimit, on a volume read-only or not: the smallest partition
 * it could shrink to (what it uses, 10% more and 256 MiB, and never below
 * the end of the MFT, which can't move) and the bytes in use; false, with
 * @why, if Windows did not leave it clean (hibernated, Fast Startup, a
 * chkdsk pending).  NtfsShrink, on a writable volume: move every cluster
 * past the new end below it and cut the volume to fit a partition of
 * @bytes (the partition table is the caller's); left marked dirty, so it
 * is checked when next mounted.  False with @why if it can't (still a
 * valid volume of the old size). */
bool   NtfsShrinkLimit(NtfsVol *v, UINT64 *min_bytes, UINT64 *used_bytes, const char **why);
bool   NtfsShrink(NtfsVol *v, UINT64 bytes, const char **why);
