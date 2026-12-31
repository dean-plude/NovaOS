/*
 * ask.h — logonui.exe's Win32 half: what the kernel wants shown, and what
 * the user did (novalogon.h)
 */
#pragma once

#include <novalogon.h>

/* Hears the kernel from now on: @news (UiNews) after each change */
int  AskStart(void);
/* What is wanted now */
void AskNow(NovaLogon *out);
/* What the user did (LOGON_SIGN_IN, LOGON_ANSWER); forgets @q */
void AskTell(NovaLogon *q);
void Wipe(void *p, unsigned long long n);
