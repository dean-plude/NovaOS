/*
 * mpssvc.h — the firewall service's parts: its rules and profiles
 * (rules.c), the list of networks (networks.c) and the registry (reg.c)
 *
 * All of it runs under the one lock mpssvc.c takes.
 */
#pragma once
#include <winsock2.h>
#include <windows.h>
#include <winternl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <novafw.h>
#include <novanet.h>

/* A line on the debug log */
void Say(const char *fmt, ...);
/* A new random GUID as "{...}" */
void NewId(char out[40]);

/* -- rules.c ----------------------------------------------------------- */
/* The profiles and rules from the registry */
void     RulesLoad(void);
/* NOVAFWC_PROFILE_*, RULE_* and RESTORE_DEFAULTS */
unsigned RulesAsk(NovaFwAsk *q);
/* Gives the kernel what is in force: on @profile (a NOVAFW_*), with the
 * adapter's addresses for LocalSubnet and DefaultGateway */
void     RulesApply(unsigned profile, const NovaAdapter *a);

/* -- networks.c -------------------------------------------------------- */
/* Looks at the adapter; true: the profile in force or the addresses changed */
bool     NetworksLook(void);
unsigned NetworksProfile(void);              /* the NOVAFW_* in force */
const NovaAdapter *NetworksAdapter(void);
/* NOVAFWC_NETWORK_* */
unsigned NetworksAsk(NovaFwAsk *q);

/* -- reg.c: HKEY_LOCAL_MACHINE, UTF-8 ----------------------------------- */
bool RegHas(const char *key);
bool RegGetNum(const char *key, const char *name, DWORD *v);
bool RegGetText(const char *key, const char *name, char *out, int cap);
void RegSetNum(const char *key, const char *name, DWORD v);
void RegSetText(const char *key, const char *name, const char *v);
void RegSetBytes(const char *key, const char *name, const void *v, DWORD n);
void RegDeleteText(const char *key, const char *name);
/* The @i'th value that is text; false past the last.  Others give name "" */
bool RegTextAt(const char *key, DWORD i, char *name, int name_cap, char *out, int cap);
int  RegCountKeys(const char *key);
