/*
 * setupapi.h — installing NovaOS on a disk, as programs ask for it
 *
 * Shared by the kernel (fs/setup.h, which does the work, and um/um_setup.c)
 * and the installer's window (userland/programs/novasetup.c):
 *
 *   NtNovaGuiCtl(0, SETUP_CTL, SETUP_CTL_*, ptr)
 *
 * Only for administrators; everything answers 0 to anyone else.
 */

#pragma once

#include "../include/types.h"

#define SETUP_CTL 67
enum {
    SETUP_CTL_INFO,            /* ptr -> SetupInfo; 1 */
    SETUP_CTL_DISKS,           /* ptr -> SetupDisk[SETUP_MAX_DISKS]; how many */
    SETUP_CTL_START,           /* ptr = SetupRequest; 1 if it started (STATUS says why not) */
    SETUP_CTL_STATUS,          /* ptr -> SetupStatus; 1 */
};

#define SETUP_MAX_DISKS  8
#define SETUP_SECTOR     512   /* what SetupPart and SetupDisk count in */
#define SETUP_MIN_BYTES  (256ull << 20)   /* smallest disk to install on */

#define SETUP_MAX_PARTS 8

/* A partition on a disk, or its free space, as Setup shows them */
typedef struct {
    UINT64 lba, sectors;
    bool   free;               /* unallocated space, not a partition */
    char   name[48];           /* "Windows (NTFS)", "EFI System", "Microsoft reserved", ... */
} SetupPart;

typedef struct {
    char      name[16];        /* "sata0" */
    char      model[41];       /* "" if it gave none */
    UINT64    bytes;
    bool      too_small;
    bool      boot;            /* NovaOS booted from it */
    bool      holds_c;         /* drive C: is saved on it */
    bool      gpt;             /* it has a GUID partition table */
    bool      windows;         /* a Windows volume or boot manager is on it */
    bool      nova;            /* NovaOS is installed on it */
    char      contents[64];    /* "Empty", "NovaOS (NOVA_EFI, NOVADATA)", ... */
    int       nparts;          /* its partitions and free spaces, in disk order */
    SetupPart parts[SETUP_MAX_PARTS];
    UINT64    free_lba, free_sectors;      /* its largest free space (1 MiB aligned) */
    bool      can_beside;      /* NovaOS fits in that free space beside the rest */
    /* Too little free space, but an NTFS volume (Windows') can shrink to
     * make room: the partition at shrink_lba, shrink_from sectors now,
     * shrink_to after (its files use shrink_used bytes) */
    bool      can_shrink;
    UINT64    shrink_lba, shrink_from, shrink_to, shrink_used;
    char      shrink_why[80];  /* why none can, when an NTFS volume is there */
    bool      fat_c;           /* its NOVADATA (drive C:) is FAT32, from an older NovaOS: Setup cannot keep it */
    bool      can_reinstall;   /* NovaOS is on it: reinstall, keeping drive C: (NOVADATA, NTFS) */
} SetupDisk;

/* How Setup installs on a disk */
typedef enum {
    SETUP_ERASE,               /* the whole disk, erased */
    SETUP_BESIDE,              /* in its largest free space, every partition on it kept */
    SETUP_SHRINK,              /* the same, after shrinking an NTFS volume to make room (can_shrink) */
    SETUP_REINSTALL,           /* over NovaOS: its ESP again, drive C: (NOVADATA) kept (can_reinstall) */
} SetupHow;

typedef enum { SETUP_IDLE, SETUP_RUNNING, SETUP_DONE, SETUP_FAILED } SetupState;
typedef struct {
    SetupState state;
    int        percent;        /* 0-100 */
    char       step[96];       /* what it is doing now */
    char       error[128];     /* when SETUP_FAILED */
    char       disk[64];       /* where: "sata0 (MODEL)" */
    bool       moved_c;        /* this session's files were copied to the new disk */
    bool       kept_c;         /* a reinstall: drive C: on the disk was kept */
} SetupStatus;

typedef struct {
    bool   live;               /* NovaOS runs from its installation media... */
    char   media[16];          /* ...a "disc" or "USB stick" */
    bool   c_saved;            /* drive C: is kept on a disk now */
    bool   vmd;                /* Intel VMD (RST) hides NVMe disks from it */
    UINT64 beside_bytes;       /* the free space NovaOS needs beside other systems */
} SetupInfo;

typedef struct { SetupDisk disk; SetupHow how; } SetupRequest;
