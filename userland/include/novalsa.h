/*
 * novalsa.h — the accounts' passwords and changes, outside the kernel
 *
 * lsass.exe checks passwords, and makes, changes and deletes accounts and
 * their profiles.  The kernel reads the accounts it needs to give programs
 * their rights (kernel/um/um_accounts.c), and is the door: programs ask it
 * (NtNovaAccount), it looks at who asks, and passes on what is lsass's.
 * lsass waits in
 *
 *   NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_LSA, NovaLsa *)
 *
 * for a question, and gives its answer when it comes back for the next
 * one.  Only the lsass.exe that the desktop started may.
 *
 * Everything here is plain C (no windows.h): the kernel includes it too.
 */
#pragma once

#define LSA_NAME_MAX     20                 /* as on Windows (NetUserAdd) */
#define LSA_PASSWORD_MAX 256
#define LSA_ADMIN    0x1u                   /* in Administrators */
#define LSA_DISABLED 0x2u

/* status: an NTSTATUS */
enum {
    LSA_NONE,                   /* (the first call has no answer to give) */
    LSA_LOGON,                  /* @name with @password: @rid */
    LSA_SIGN_IN,                /* the same, on the screen: its profile is made if there is none */
    LSA_PROFILE,                /* @rid's profile is made */
    LSA_ADD,                    /* @name with @password and @flags: @rid */
    LSA_DELETE,                 /* @rid */
    LSA_DELETE_PROFILE,         /* @rid's folder, registry hive and entry (its account may be gone) */
    LSA_SET_PASSWORD,           /* @rid's is @password from now on ("": none) */
    LSA_CHANGE_PASSWORD,        /* the same if @old is its password */
    LSA_RENAME,                 /* @rid is @name from now on */
    LSA_SET_FLAGS,              /* @rid's @flags */
    LSA_SET_PICTURE,            /* @rid's picture is the file @password ("": none) */
};

typedef struct {
    unsigned int op, seq;                   /* (seq: the kernel's, an answer goes with its question) */
    unsigned int status;
    unsigned int rid, flags;
    char name[LSA_NAME_MAX + 1];
    char password[LSA_PASSWORD_MAX + 1], old[LSA_PASSWORD_MAX + 1];
} NovaLsa;
