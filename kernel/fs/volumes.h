/*
 * volumes.h — the FAT and NTFS volumes on a disk, mounted to look at them
 *
 * The kernel looks for drive C:'s volume and the EFI System Partition with
 * these; Setup, which is a program (userland/programs/setuphost.c), is
 * built from the same file to see what is on the disks.
 */

#pragma once

#include "block.h"
#include "fat.h"
#include "ntfs.h"

/* One of them: a FAT or an NTFS volume, at @lba on @dev */
typedef struct { FatVol *vol; NtfsVol *ntfs; BlockDev *dev; UINT64 lba; } DiskVol;

bool        DiskVolMount(BlockDev *d, UINT64 lba, DiskVol *c);
void        DiskVolFree(DiskVol *c);
const char *DiskVolLabel(const DiskVol *c);

/* The volumes on @d (a whole-disk volume, or MBR/GPT partitions); how many
 * (at most @max).  *blank: the disk's first sectors are all zero. */
int  DiskVolumes(BlockDev *d, DiskVol *out, int max, bool *blank);
/* ... the FAT ones; the caller unmounts them */
int  DiskFatVolumes(BlockDev *d, FatVol **out, int max, bool *blank);
/* ... their labels, as "NOVA_EFI, NOVADATA"; returns how many volumes there are */
int  DiskLabels(BlockDev *d, char *out, int cap, bool *blank);
