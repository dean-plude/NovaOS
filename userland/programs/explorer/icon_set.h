/* Win32 access to the desktop icon packs installed under Windows\\Web. */
#pragma once

#include <windows.h>

#define SHELL_ICON_SET_ROOT L"C:\\Windows\\Web\\Icons"
#define SHELL_ICON_BEAM_DIR SHELL_ICON_SET_ROOT L"\\Beam"

BOOL ShellIconSetPath(WCHAR path[MAX_PATH], LPCWSTR directory, LPCWSTR name);
BOOL ShellIconSetKnownFile(LPCWSTR name);
BOOL ShellIconSetIsPack(LPCWSTR directory);
BOOL ShellIconSetRead(WCHAR set[MAX_PATH]);
BOOL ShellIconSetWrite(LPCWSTR set);
BOOL ShellIconSetTrack(WCHAR set[MAX_PATH]);
HICON ShellIconSetFile(LPCWSTR path, int size);
HICON ShellIconSetAsset(LPCWSTR directory, LPCWSTR filename, int size);
HICON ShellIconSetStock(LPCWSTR set, LPCWSTR beam_path, int size);
HICON ShellIconSetBuiltin(LPCWSTR name, int size);
