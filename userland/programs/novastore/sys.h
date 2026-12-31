/*
 * sys.h — what the App Store (programs/novastore.c) asks of Windows: files
 * fetched over HTTPS (WinHTTP, each on a thread of its own), the programs
 * it starts and follows, and its folder.  Text is UTF-8; no windows.h.
 */
#pragma once
#include <stdbool.h>

/* -- Fetching -- */
enum { FETCH_BUSY, FETCH_DONE, FETCH_FAILED };
typedef struct {
    int  state;                             /* FETCH_* */
    int  status;                            /* DONE: the HTTP status; only a 200's body was kept */
    bool again;                             /* FAILED: another try may work (not a bad certificate, a full disk...) */
    unsigned long long got;                 /* bytes of the body so far */
    char host[128];                         /* the server asked last (redirects lead to others) */
    char error[96];                         /* FAILED: why, in words */
    const char *data;                       /* DONE, not into a file: the body, NUL-terminated, until FetchEnd */
    unsigned len;
} Fetch;
/* GET @url, into @file (which appears once it is whole) or, @file NULL, into
 * memory; a body over @max bytes fails (0: any size).  Redirects are
 * followed, from https to https only.  NULL: no memory */
void *FetchStart(const char *url, const char *file, unsigned max);
void  FetchLook(void *fetch, Fetch *out);
void  FetchEnd(void *fetch);                /* gives it up when it still runs */

/* -- Programs -- */
bool  SysIsAdmin(void);                     /* this program may change the machine */
/* @cmd: its whole command line; @hidden: a console program that shows none.
 * NULL: it did not start, @why says why */
void *SysStart(const char *exe, const char *cmd, const char *dir, bool hidden, char *why, int cap);
/* It ended (and is let go of): its exit code, and @why in words when it crashed ("" otherwise) */
bool  SysEnded(void *run, unsigned *code, char *why, int cap);
void  SysLetGo(void *run);                  /* it runs on by itself */
/* This program again, as administrator (UAC asks), with @args */
bool  SysAgainAsAdmin(const char *args);
bool  SysOnline(void);                      /* the network has an address */

/* -- The App Store's folder: C:\Windows\AppStore, which an administrator's
 * App Store writes; a standard user's keeps what it fetches in their own
 * AppData, and the newer of the two files is read -- */
char *SysLoad(const char *name, unsigned max, unsigned *len);   /* for free(); NULL: none, or over @max */
bool  SysHas(const char *name);
bool  SysSave(const char *name, const void *data, unsigned len);
void  SysDrop(const char *name);
/* Delete the files in its folder @dir that @keep does not want */
void  SysPrune(const char *dir, bool (*keep)(const char *name));

/* -- "store ..." from the Terminal (programs/store.c) -- */
/* The command store.exe asks, as WmActivateOpenWith's text @what says where
 * to find it; false: there is none, or a program with fewer rights than
 * this one asks.  Then answer it */
typedef struct { unsigned pid; unsigned long long at; } SysAsker;
bool  SysCommand(const char *what, SysAsker *who, char *cmd, int cap);
void  SysAnswer(const SysAsker *who, const char *text);
