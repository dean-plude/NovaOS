/*
 * novasys.h — what Settings asks of the kernel that no Windows function
 * gives (kernel/um/um_system.c):
 *
 *   NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_*, ptr)
 *
 * This PC's facts, drive C:'s use, NovaOS's updater, Reset this PC, and
 * the desktop's theme, wallpaper picture and icon set.  Everything else on
 * its pages goes through the calls other programs use.  A program of low
 * integrity (a browser's sandbox) gets 0 from all of it, and RESET is an
 * administrator's.
 *
 * Everything here is plain C (no windows.h): the kernel includes it too.
 */
#pragma once

#define SYSTEM_CTL 68
enum {
    SYSTEM_CTL_INFO,           /* ptr -> NovaSysInfo; 1 */
    SYSTEM_CTL_DISK,           /* ptr -> NovaSysDisk; 1 */
    SYSTEM_CTL_UPDATE,         /* ptr -> NovaSysUpdate; 1 */
    SYSTEM_CTL_UPDATE_CHECK,   /* 1: asking the channel (UPDATE says what came of it) */
    SYSTEM_CTL_UPDATE_INSTALL, /* 1: downloading and staging the newer version */
    SYSTEM_CTL_RESET,          /* 1: the next start resets this PC, keeping the files (the caller restarts) */
    SYSTEM_CTL_THEME,          /* ptr = unsigned int: the desktop shows and keeps this theme (kernel/wm/themes.h) */
    SYSTEM_CTL_PICTURE,        /* ptr = NOVASYS_PATH bytes, a PNG's path on drive C: the wallpaper, in the Aurora theme */
    SYSTEM_CTL_ICONSET,        /* ptr = NOVASYS_PATH bytes, a folder of C:\Windows\Web\Icons ("": the built-in icons) */
};

#define NOVASYS_PATH  260
#define NOVASYS_HEADS 8

typedef struct {
    char version[32];                        /* NovaOS's */
    char display_driver[64], display_adapter[64];   /* (the adapter's name: "" if not known) */
    char head[NOVASYS_HEADS][48];            /* each display's adapter (display 1 first) */
    unsigned int can_flip;                   /* the screen changes by page flipping */
    unsigned int roots, roots_imported;      /* trusted root certificates (HTTPS); imported by the user */
    unsigned int personal;                   /* certificates in the personal store that Wi-Fi can sign in with */
} NovaSysInfo;

typedef struct {
    unsigned int direct;                     /* C: is a volume of a disk itself (docs/design/disk-c.md) */
    unsigned int saved;                      /* else: what it holds is saved to a disk */
    unsigned int has_space;                  /* free and total are the disk's */
    unsigned int files;                      /* files on it, and their bytes (not counted on a direct volume: 0) */
    unsigned long long bytes, free, total;
    char where[48];                          /* the disk, in words */
} NovaSysDisk;

/* NovaSysUpdate.state (kernel/fs/update.h's UpdateState) */
enum {
    NOVASYS_UPDATE_IDLE, NOVASYS_UPDATE_CHECKING, NOVASYS_UPDATE_CURRENT, NOVASYS_UPDATE_AVAILABLE,
    NOVASYS_UPDATE_DOWNLOADING, NOVASYS_UPDATE_READY, NOVASYS_UPDATE_FAILED,
};
typedef struct {
    unsigned int       state, busy;
    unsigned long long size, got;            /* bytes to download, and downloaded so far */
    char version[32];                        /* the channel's */
    char notes[160], step[96], error[192];
    char notice[192];                        /* what became of the last update at this start, or "" */
    char channel[512];                       /* where updates come from */
} NovaSysUpdate;
