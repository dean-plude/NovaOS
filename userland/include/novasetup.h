/*
 * novasetup.h — installing NovaOS on a disk
 *
 * setuphost.exe does the work (userland/programs/setuphost.c), as Windows'
 * SetupHost.exe does behind its window: it writes the disk through
 * \\.\PhysicalDriveN.  This has both of its connections:
 *
 *   - with what asks for it, the installer's window (novasetup.exe) and
 *     `install` in the Terminal: a named pipe, SETUP_PIPE, a SetupQuestion
 *     in and a SetupAnswer out.  SetupAsk (programs/novasetup/asksetup.c) does
 *     that, and starts setuphost.exe when it is not running.  It goes on
 *     if the one that asked ends;
 *   - with the kernel, for what only it has: the installation media the
 *     bootloader left in memory and the files that came beside it
 *     (NtNovaGuiCtl(0, SETUP_CTL, SETUP_CTL_*, ptr), kernel/um/um_setup.c),
 *     and the disks themselves (IOCTL_NOVA_DISK_*, kernel/um/um_disk.c).
 *
 * All of it is an administrator's.  Everything here is plain C (no
 * windows.h): the kernel includes it too.
 */

#pragma once

#include <stdbool.h>

/* -----------------------------------------------------------------------
 * The kernel's part
 * ----------------------------------------------------------------------- */
#define SETUP_CTL 67
enum {
    SETUP_CTL_INFO,            /* ptr -> SetupMedia; 1 */
    SETUP_CTL_READ,            /* ptr = SetupMediaRead: a piece of the installation media; the bytes copied */
    SETUP_CTL_FILE,            /* ptr = SetupMediaFile: the path of a file beside the kernel; 1, or 0 past the last */
};

typedef struct {
    unsigned int       live;                 /* NovaOS runs from its installation media... */
    char               media[16];            /* ...a "disc" or "USB stick" */
    unsigned int       c_saved;              /* drive C: is kept on a disk now */
    unsigned int       vmd;                  /* Intel VMD (RST) hides NVMe disks from it */
    unsigned long long kernel, loader;       /* the media's kernel and boot loader, in bytes; 0: not in memory */
    unsigned long long files;                /* the files beside the kernel, all of them, in bytes */
} SetupMedia;

typedef struct {
    unsigned int       loader;               /* 1: of the boot loader, 0: of the kernel */
    unsigned int       size;                 /* how much, */
    unsigned long long at;                   /* from where, */
    unsigned long long to;                   /* and where to */
} SetupMediaRead;

typedef struct {
    unsigned int index;
    char         path[260];                  /* on drive C:, as "\Windows\Web\..." */
} SetupMediaFile;

/* What IOCTL_NOVA_DISK_INFO says of a disk (\\.\PhysicalDriveN) */
#define SETUP_DISK_BOOT      1               /* the USB stick NovaOS is running from */
#define SETUP_DISK_C         2               /* drive C: is saved on it... */
#define SETUP_DISK_C_PLACE   4               /* ...and used there in place: it can't go */
#define SETUP_DISK_REMOVABLE 8
typedef struct {
    char               name[16];             /* "sata0" */
    char               model[41];            /* "" if it gave none */
    unsigned int       flags;
    unsigned long long sectors;
} SetupDiskInfo;

/* IOCTL_NOVA_DISK_TAKE's argument.  A disk that was taken has no drives:
 * the handle that took it reads and writes its sectors, except those of
 * drive C:'s volume, until it gives the disk back or is closed */
enum {
    SETUP_GIVE,                              /* its drives come back */
    SETUP_TAKE,
    SETUP_TAKE_ALL,                          /* drive C:'s volume too: C: is in memory only from now on */
};

/* -----------------------------------------------------------------------
 * setuphost.exe's part
 * ----------------------------------------------------------------------- */
#define SETUP_PIPE       "\\\\.\\pipe\\NovaSetup"

#define SETUP_MAX_DISKS  8
#define SETUP_SECTOR     512                 /* what SetupPart and SetupDisk count in */
#define SETUP_MIN_BYTES  (256ull << 20)      /* smallest disk to install on */
#define SETUP_MAX_PARTS  8

/* A partition on a disk, or its free space, as Setup shows them */
typedef struct {
    unsigned long long lba, sectors;
    bool free;                               /* unallocated space, not a partition */
    char name[48];                           /* "Windows (NTFS)", "EFI System", "Microsoft reserved", ... */
} SetupPart;

typedef struct {
    char      name[16];                      /* "sata0" */
    char      model[41];                     /* "" if it gave none */
    unsigned long long bytes;
    bool      too_small;
    bool      boot;                          /* NovaOS booted from it */
    bool      holds_c;                       /* drive C: is saved on it */
    bool      gpt;                           /* it has a GUID partition table */
    bool      windows;                       /* a Windows volume or boot manager is on it */
    bool      nova;                          /* NovaOS is installed on it */
    char      contents[64];                  /* "Empty", "NovaOS (NOVA_EFI, NOVADATA)", ... */
    int       nparts;                        /* its partitions and free spaces, in disk order */
    SetupPart parts[SETUP_MAX_PARTS];
    unsigned long long free_lba, free_sectors;      /* its largest free space (1 MiB aligned) */
    bool      can_beside;                    /* NovaOS fits in that free space beside the rest */
    /* Too little free space, but an NTFS volume (Windows') can shrink to
     * make room: the partition at shrink_lba, shrink_from sectors now,
     * shrink_to after (its files use shrink_used bytes) */
    bool      can_shrink;
    unsigned long long shrink_lba, shrink_from, shrink_to, shrink_used;
    char      shrink_why[80];                /* why none can, when an NTFS volume is there */
    bool      fat_c;                         /* its NOVADATA (drive C:) is FAT32, from an older NovaOS: Setup cannot keep it */
    bool      can_reinstall;                 /* NovaOS is on it: reinstall, keeping drive C: (NOVADATA, NTFS) */
} SetupDisk;

/* How Setup installs on a disk */
typedef enum {
    SETUP_ERASE,                             /* the whole disk, erased */
    SETUP_BESIDE,                            /* in its largest free space, every partition on it kept */
    SETUP_SHRINK,                            /* the same, after shrinking an NTFS volume to make room (can_shrink) */
    SETUP_REINSTALL,                         /* over NovaOS: its ESP again, drive C: (NOVADATA) kept (can_reinstall) */
} SetupHow;

typedef enum { SETUP_IDLE, SETUP_RUNNING, SETUP_DONE, SETUP_FAILED } SetupState;
typedef struct {
    SetupState state;
    int        percent;                      /* 0-100 */
    char       step[96];                     /* what it is doing now */
    char       error[128];                   /* when SETUP_FAILED */
    char       disk[64];                     /* where: "sata0 (MODEL)" */
    bool       moved_c;                      /* this session's files were copied to the new disk */
    bool       kept_c;                       /* a reinstall: drive C: on the disk was kept */
} SetupStatus;

typedef struct {
    bool   live;                             /* NovaOS runs from its installation media... */
    char   media[16];                        /* ...a "disc" or "USB stick" */
    bool   c_saved;                          /* drive C: is kept on a disk now */
    bool   vmd;                              /* Intel VMD (RST) hides NVMe disks from it */
    unsigned long long beside_bytes;         /* the free space NovaOS needs beside other systems */
} SetupInfo;

enum { SETUP_ASK_INFO, SETUP_ASK_DISKS, SETUP_ASK_START, SETUP_ASK_STATUS };
typedef struct {
    unsigned int what;                       /* SETUP_ASK_* */
    SetupHow     how;                        /* START: how, */
    SetupDisk    disk;                       /* and on which of the disks SETUP_ASK_DISKS gave */
} SetupQuestion;
typedef struct {
    int         ok;                          /* DISKS: how many; START: 1 if it started (status says why not) */
    SetupInfo   info;
    SetupStatus status;
    SetupDisk   disk[SETUP_MAX_DISKS];
} SetupAnswer;

/* Asks setuphost.exe: true with its answer in *@a; false when this program
 * is not an administrator's (@a->ok is -1) or setuphost.exe does not answer
 * (0); @a->status.error says so */
bool SetupAsk(const SetupQuestion *q, SetupAnswer *a);
