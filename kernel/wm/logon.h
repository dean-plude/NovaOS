/* Trusted logon state and protected desktop handoff. The visible sign-in
 * and lock UI is owned by the kernel-launched Ring 3 nova_shell.exe. */
#pragma once

#include "../include/types.h"

bool LogonStart(void);
bool LogonTakeFirstSignIn(void);
bool LogonActive(void);
void LogonLock(void);
void LogonPoll(void);
void LogonSwitchTo(UINT32 rid);
void LogonRequestSwitchTo(UINT32 session, UINT32 rid);
void LogonSignOut(UINT32 rid);
bool LogonCompleteSecure(UINT32 rid);
