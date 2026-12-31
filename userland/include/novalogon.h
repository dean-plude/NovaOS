/*
 * novalogon.h — the sign-in and lock screen, UAC's prompt and the screen
 * while the machine restarts or shuts down, outside the kernel
 *
 * The kernel decides when one is wanted, who may be signed in and what
 * becomes of the answer (kernel/wm/logon.c), and has lsass.exe check
 * passwords.  logonui.exe draws them and hears the user.  It calls
 *
 *   NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_LOGON, NovaLogon *)
 *
 * Only the logonui.exe that the desktop started may.  Plain C: the kernel
 * includes this too.
 */
#pragma once

#define LOGON_ACCOUNTS     8
#define LOGON_NAME_MAX     20
#define LOGON_PASSWORD_MAX 256

enum {                                      /* op */
    LOGON_WAIT,                 /* waits until something is not as it was at @seq, and says all of it */
    LOGON_SIGN_IN,              /* @rid with @password, on the sign-in or the lock screen */
    LOGON_ANSWER,               /* prompt @serial: @yes, with @name and @password if it asks for them */
    LOGON_SHOWN,                /* the machine goes: @serial, which says so, is on the screen */
};

enum {                                      /* screen */
    LOGON_NONE, LOGON_BOOT, LOGON_LOCK, LOGON_CONSENT, LOGON_CREDENTIALS,
    LOGON_RESTARTING, LOGON_SHUTTING_DOWN,
    LOGON_OFF,                  /* it did not power itself off: whoever is there may */
};

typedef struct {
    unsigned rid, password, signed_in;      /* it has a password; it is signed in, here or switched away from */
    char     name[LOGON_NAME_MAX + 1], full[64];
    char     picture[96];                   /* a PNG's path, or "" */
} LogonAccount;

typedef struct {
    unsigned op;
    unsigned seq;
    unsigned screen, serial;                /* what is wanted; counts each time one comes up */
    unsigned checking;                      /* lsass is looking at the last password */
    unsigned status, tries;                 /* what became of the last one (an NTSTATUS; 0 for none), and how many there were */
    unsigned me;                            /* the account whose desktop is behind it */
    unsigned rid;                           /* the account to choose first; LOGON_SIGN_IN's */
    unsigned accounts;
    LogonAccount account[LOGON_ACCOUNTS];
    char     path[160];                     /* the program that asks to run as administrator */
    unsigned yes;
    char     name[LOGON_NAME_MAX + 1], password[LOGON_PASSWORD_MAX + 1];
} NovaLogon;
