#pragma once

#include <windows.h>

BOOL NetshFirewallWrites(int count, WCHAR **args);
int NetshFirewall(int count, WCHAR **args);
