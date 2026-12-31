/*
 * novasys.h — what Settings and the Terminal's commands ask of the kernel
 * that no Windows function gives (kernel/um/um_system.c, um_report.c):
 *
 *   NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_*, ptr)
 *
 * This PC's facts, drive C:'s use, staging an update, Reset this PC, and
 * the desktop's theme, wallpaper picture and icon set.  Everything else on
 * its pages goes through the calls other programs use.  A program of low
 * integrity (a browser's sandbox) gets 0 from all of it, and RESET, staging an
 * update and changing the certificates are an administrator's.
 *
 * Everything here is plain C (no windows.h): the kernel includes it too.
 */
#pragma once

#define SYSTEM_CTL 68
enum {
    SYSTEM_CTL_INFO,           /* ptr -> NovaSysInfo; 1 */
    SYSTEM_CTL_DISK,           /* ptr -> NovaSysDisk; 1 */
    SYSTEM_CTL_UPDATE,         /* ptr -> NovaSysUpdate; 1 */
    SYSTEM_CTL_UPDATE_STAGE,   /* ptr = NovaSysStage: writes an update for the next start; 1 done, or 0 with its error */
    SYSTEM_CTL_RESET,          /* 1: the next start resets this PC, keeping the files (the caller restarts) */
    SYSTEM_CTL_THEME,          /* ptr = unsigned int: the desktop shows and keeps this theme (kernel/wm/themes.h) */
    SYSTEM_CTL_PICTURE,        /* ptr = NOVASYS_PATH bytes, a PNG's path on drive C: the wallpaper, in the Aurora theme */
    SYSTEM_CTL_ICONSET,        /* ptr = NOVASYS_PATH bytes, a folder of C:\Windows\Web\Icons ("": the built-in icons) */
    SYSTEM_CTL_REPORT,         /* ptr = NovaSysReport; NOVASYS_REPORT_* */
    SYSTEM_CTL_SIGNIN,         /* ptr = NovaSignin (novasignin.h): the Wi-Fi service answers and waits for the next question */
    SYSTEM_CTL_EXIT,           /* ptr = NovaSysExit: how a process ended; 1, or 0 if the handle is not a process's */
    SYSTEM_CTL_LSA,            /* ptr = NovaLsa (novalsa.h): lsass.exe answers and waits for the next question */
    SYSTEM_CTL_SERIAL,         /* ptr = NovaSysSerial: the Terminal's text on the serial port; 1 */
    SYSTEM_CTL_LOGON,          /* ptr = NovaLogon (novalogon.h): logonui.exe hears what to show and says what the user did */
};

#define NOVASYS_PATH  260
#define NOVASYS_HEADS 8

typedef struct {
    char version[32];                        /* NovaOS's */
    char display_driver[64], display_adapter[64];   /* (the adapter's name: "" if not known) */
    char head[NOVASYS_HEADS][48];            /* each display's adapter (display 1 first) */
    unsigned int can_flip;                   /* the screen changes by page flipping */
} NovaSysInfo;

typedef struct {
    unsigned int direct;                     /* C: is a volume of a disk itself (docs/design/disk-c.md) */
    unsigned int saved;                      /* else: what it holds is saved to a disk */
    unsigned int has_space;                  /* free and total are the disk's */
    unsigned int files;                      /* files on it, and their bytes (not counted on a direct volume: 0) */
    unsigned long long bytes, free, total;
    char where[48];                          /* the disk, in words */
} NovaSysDisk;

/* What the kernel knows of NovaOS's updates.  The rest is the update
 * service's (novaupdate.h), which has the kernel stage the files it
 * downloaded: they start at the next restart (kernel/fs/update.h) */
typedef struct {
    char notice[192];                        /* what became of the last update at this start, or "" */
    char ready[32];                          /* the version that waits for the restart, or "" */
    char live[32];                           /* NovaOS runs from its installation "disc" or "stick"; "" installed */
    char test_key[65];                       /* a second key to trust, which QEMU's host gives for the self-tests, or "" */
} NovaSysUpdate;
typedef struct {
    char          kernel[NOVASYS_PATH], loader[NOVASYS_PATH];   /* on drive C:; loader "": none */
    unsigned char kernel_sha256[32], loader_sha256[32];
    char          version[32];               /* the kernel's, as the channel names it */
    char          error[192];                /* why not */
} NovaSysStage;

/* A report by the kernel on itself or the hardware, as text (nova.exe):
 *   mem, devices, dmesg, vol, sync, watchdog, hwcheck, "hwcheck mic",
 *   "hwcheck mic sleep", usbcheck; and for administrators "watchdog test",
 *   profile, "profile on [DELAY LENGTH]", "trace NAME" and "trace off" */
enum { NOVASYS_REPORT_UNKNOWN, NOVASYS_REPORT_OK, NOVASYS_REPORT_DENIED };
typedef struct {
    char               what[128];
    unsigned long long text;                 /* where the text goes: lines, each with its \n */
    unsigned int       cap, len;             /* the room there, and what came */
} NovaSysReport;

/* How the process @process (a handle) ended, in words the kernel has: the
 * Terminal shows them under a program that crashed or was stopped.
 * @process 0: @why says why the last program the caller tried did not start */
typedef struct {
    unsigned long long process;
    unsigned int       exited, status;
    char               name[64];             /* "hello.exe" */
    char               why[96];              /* "crashed: ...", "stopped (Ctrl+C)", or "" if it ended by itself */
    char               report[80];           /* the crash report's path, or "" */
} NovaSysExit;

/* "serial on" in a Terminal: every Terminal's text goes to the serial port
 * too, for a test harness that drives it */
enum { NOVASYS_SERIAL_OFF, NOVASYS_SERIAL_ON, NOVASYS_SERIAL_WRITE };   /* WRITE: nothing while it is off */
typedef struct {
    unsigned int       op, len;
    unsigned long long text;
} NovaSysSerial;

