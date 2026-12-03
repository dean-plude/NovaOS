/* Account identity and picture lookup through Win32. */
#pragma once

#include <stdbool.h>
#include <stdio.h>
#include <winsec.h>
#include <wchar.h>

static bool account_sid(LPCWSTR name, LPWSTR *string)
{
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD sid_bytes = sizeof(sid), domain_chars = 64;
    WCHAR domain[64];
    SID_NAME_USE use;
    return LookupAccountNameW(NULL, name, sid, &sid_bytes, domain, &domain_chars, &use) &&
           ConvertSidToStringSidW(sid, string);
}

static void account_picture_path(LPCWSTR name, WCHAR path[MAX_PATH])
{
    LPWSTR sid = NULL;
    path[0] = 0;
    if (!account_sid(name, &sid)) return;
    WCHAR key[160];
    swprintf(key, ARRAYSIZE(key), L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\%ls", sid);
    LocalFree(sid);
    DWORD size = MAX_PATH * sizeof(WCHAR);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"Image192", RRF_RT_REG_SZ, NULL, path, &size)) path[0] = 0;
}
