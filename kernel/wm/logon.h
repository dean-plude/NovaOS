/*
 * logon.h — the sign-in and lock screen and User Account Control's prompt:
 * when one is wanted, and what its answer does
 *
 * logonui.exe draws them and hears the user (userland/programs/logonui.c,
 * as Windows' LogonUI.exe and consent.exe); it says what they answered
 * (userland/include/novalogon.h).  While one is wanted no other window has
 * the keyboard or the mouse (WmSetSecure), and the sign-in screen hides
 * what is behind it even when logonui.exe does not draw.
 *
 * The sign-in screen comes at boot, when an account has to be chosen or
 * its password typed (um_account_signin_required), and at a sign-out.
 * Win+L, the Start menu's Lock and LockWorkStation lock the screen: the
 * account signed in must type its password to go on.  With more than one
 * account, signing in as another switches to it, the first one's programs
 * still running.
 */

#pragma once

#include "../include/types.h"

/* At the desktop's start: show the sign-in screen if it is needed.  True
 * when an account is signed in already (no screen) */
bool LogonStart(void);
/* The boot's first sign-in happened (once: then false) */
bool LogonTakeFirstSignIn(void);
/* The desktop loop: what was asked for and answered since */
void LogonPoll(void);

/* The sign-in or lock screen is wanted; it or a prompt is */
bool LogonActive(void);
/* Counts each time one comes up */
UINT32 LogonSerial(void);

/* Lock the screen (any thread) */
void LogonLock(void);
/* Fast user switching: the sign-in screen with account @rid chosen (the
 * Start menu's account list); the one signed in keeps its programs */
void LogonSwitchTo(UINT32 rid);
/* Sign @rid out (any thread: Start's Sign out, ExitWindowsEx(EWX_LOGOFF)):
 * its programs are ended; the sign-in screen follows if it was on it */
void LogonSignOut(UINT32 rid);

/* The machine restarts or shuts down (the desktop's thread): the screen
 * that says so, LOGON_RESTARTING ..., over everything from the next
 * LogonPoll on, and nobody signs in or answers any more; whether
 * logonui.exe has it on the screen */
void LogonLeave(UINT32 screen);
bool LogonLeaveShown(void);

/* A program is to run as administrator (ShellExecute's "runas" verb, or a
 * manifest asking for requireAdministrator or highestAvailable): ask, the
 * calling thread sleeping until the answer (never the desktop's thread).
 * @path: the program; @credentials: ask for an administrator's name and
 * password rather than Yes or No.  Returns the account that agreed: @self
 * for Yes, the administrator whose password was typed, or 0 for No (or no
 * desktop to ask on) */
UINT32 ConsentAsk(const char *path, bool credentials, UINT32 self);

/* logonui.exe's call (SYSTEM_CTL_LOGON) */
UINT64 LogonCtl(UINT64 ptr);
