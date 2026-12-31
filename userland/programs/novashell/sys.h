/*
 * sys.h — novashell.exe's Win32 half (sys.c), for its drawing files, which
 * do not include windows.h
 */
#pragma once

#include <novashell.h>
#include <stdbool.h>

/* -- The kernel's half (novashell.h) -- */
unsigned long long SysShell(unsigned long long arg, unsigned op, void *ptr);
/* Hears the kernel from now on: UiNews after each change */
bool SysListen(void);
/* The state now: what the user asked for (ask, SHELL_FIRST_START) is told once */
void SysState(NovaShellState *out);

/* -- The registry: text; false if there is none -- */
bool SysRegText(bool user, const char *key, const char *name, char *out, int cap);
bool SysRegSetText(const char *key, const char *name, const char *value);     /* the user's */

/* -- Accounts -- */
typedef struct { unsigned rid; bool signed_in; char name[64]; } SysAccount;
/* The user: the name to show, and the picture's path or "" */
void SysMe(char *name, int name_cap, char *picture, int picture_cap);
/* The others who may sign in; how many */
int  SysOthers(SysAccount *out, int max);

/* -- Programs -- */
/* Starts @exe with command line @cmd in folder @dir, on a thread of its own */
void SysRun(const char *exe, const char *cmd, const char *dir);
/* ... as an administrator: UAC asks */
void SysRunElevated(const char *exe, const char *args, const char *dir);
/* Another number once the file at @path has changed */
unsigned long long SysFileStamp(const char *path);
/* Whether the program at @exe is one with windows, not a console's */
bool SysIsGui(const char *exe);

/* The applications of the packages installed for the user (userland/
 * programs/appx.c records them): @each for every one that is listed */
typedef void (*SysPackageFn)(const char *name, const char *exe, const char *logo);
void SysPackages(SysPackageFn each);

/* -- The PC -- */
void SysRestart(void);
void SysShutDown(void);
void SysSleep(void);
void SysLock(void);
void SysSignOut(void);
/* One line on the network; whether it is up */
bool SysNetwork(char *out, int cap);

void SysMutex(bool take);                    /* one, for what threads share */
