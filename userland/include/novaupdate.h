/*
 * novaupdate.h — asking the update service (programs/novaupdate.c)
 *
 * NovaOS updates itself from its update channel: the service looks for a
 * newer version there, downloads it and has the kernel stage it for the
 * next restart (kernel/fs/update.h).  Settings and `update` in the Terminal
 * talk to it over a named pipe: one UPDATE_ASK_* byte in, a NovaUpdate out.
 * UpdateAsk (programs/novaupdate/ask.c) does that.
 */
#pragma once

#define UPDATE_PIPE "\\\\.\\pipe\\NovaUpdate"
#define UPDATE_KEY  "SOFTWARE\\NovaOS\\Update"     /* HKLM: "Channel", where updates come from ("": the releases) */

enum { UPDATE_ASK_STATUS, UPDATE_ASK_CHECK, UPDATE_ASK_INSTALL };

typedef enum {
    UPDATE_IDLE,            /* not checked yet */
    UPDATE_CHECKING,
    UPDATE_CURRENT,         /* this is the newest version */
    UPDATE_AVAILABLE,       /* a newer one: version, size, notes */
    UPDATE_DOWNLOADING,     /* and checking and writing it (step, got) */
    UPDATE_READY,           /* staged: restart to finish */
    UPDATE_FAILED,          /* error */
} UpdateState;

typedef struct {
    unsigned int       state, busy;          /* busy: a check or an install is running */
    unsigned long long size, got;            /* bytes to download, and downloaded so far */
    char version[32];                        /* the channel's */
    char notes[160], step[96], error[192];
    char notice[192];                        /* what became of the last update at this start, or "" */
    char channel[512];                       /* where updates come from */
} NovaUpdate;

/* The service's status after what was asked, 1; or 0 when it does not
 * answer within @wait_ms (@out then says so as its error).  A check or an
 * install that cannot start (one is running, no network) says why in it */
int UpdateAsk(int what, NovaUpdate *out, unsigned wait_ms);
