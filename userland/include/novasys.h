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
    SYSTEM_CTL_CERT,           /* ptr = NovaSysCert; 1 done, or 0 with its error */
    SYSTEM_CTL_EXIT,           /* ptr = NovaSysExit: how a process ended; 1, or 0 if the handle is not a process's */
    SYSTEM_CTL_SERIAL,         /* ptr = NovaSysSerial: the Terminal's text on the serial port; 1 */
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

/* The certificates HTTPS and the Wi-Fi sign-in trust and use (certutil.exe) */
enum {
    NOVASYS_CERT_ROOT,          /* the trusted root @index: its name; count: 1 if the user imported it.  0: no more */
    NOVASYS_CERT_PERSONAL,      /* the personal store's entry @index: name and issuer ("": removed).  0: no more */
    NOVASYS_CERT_ADD_ROOTS,     /* trust the CA certificates in a file; count: how many */
    NOVASYS_CERT_ADD_PERSONAL,  /* a .pfx file's certificate and key into the personal store; name: whose */
    NOVASYS_CERT_DELETE_ROOTS,  /* the imported root(s) called @id, or with that SHA-1 thumbprint; count, name */
    NOVASYS_CERT_DELETE_PERSONAL,
};
#define NOVASYS_CERT_MAX (1u << 20)          /* the largest file */
typedef struct {
    unsigned int       op, index;
    unsigned long long data;                 /* ADD_*: the file's contents, in the caller's memory */
    unsigned int       size;
    unsigned int       count;
    char               id[256];              /* DELETE_*; ADD_PERSONAL: the file's password */
    char               name[72], issuer[64];
    char               error[96];
} NovaSysCert;
