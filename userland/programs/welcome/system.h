/*
 * system.h — what Welcome (programs/welcome.c) reads and changes: time
 * zones, keyboard layouts, the display's modes and the user's name.
 * system.c does it with Win32; text is UTF-8.
 */
#pragma once
#include <stdbool.h>

/* Time zones, west to east as Windows lists them, by index */
int         SysZones(void);
const char *SysZoneName(int i);                /* "(UTC-06:00) Chicago, ..." */
const char *SysZoneKey(int i);                 /* "Central Standard Time" */
int         SysZoneCurrent(void);
void        SysZoneNow(int i, int *hour, int *minute, bool *dst);
bool        SysZoneSet(int i);

/* Keyboard layouts, by index.  Setting one is in effect at once */
int         SysKeyboards(void);
const char *SysKeyboardName(int i);            /* "German" */
const char *SysKeyboardId(int i);              /* "00000407" */
int         SysKeyboardCurrent(void);
bool        SysKeyboardSet(int i);
/* An accented letter's letter and accent (for drawing it with a font that
 * has only ASCII) */
bool        SysDecompose(unsigned short c, unsigned short *base, unsigned short *accent);

/* The first display's modes, by index */
bool        SysModeAt(int i, int *w, int *h);
void        SysModeNow(int *w, int *h);
bool        SysModeSet(int w, int h);          /* and keeps it from then on */

/* The name given before, or false */
bool        SysUserName(char *out, int cap);
/* The first-boot setup is finished: the name goes to the account signed in,
 * to Windows' RegisteredOwner and to NovaOS's own setup values */
bool        SysFinish(const char *name);
