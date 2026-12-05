#pragma once
#include <windows.h>

/* Explicit per-user choices override the build profile's shell defaults. */
static inline BOOL ExplorerPreviewEnabled(LPCWSTR name)
{
    DWORD value = 0, size = sizeof(value);
    LSTATUS result = RegGetValueW(HKEY_CURRENT_USER, L"Software\\NovaOS\\Personalization",
                                 name, RRF_RT_REG_DWORD, NULL, &value, &size);
    if (result == ERROR_SUCCESS) return value == 1;
#if defined(NOVA_WM_SURFACES_ONLY) || defined(NOVA_SHELL_RING3)
    if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) return TRUE;
#endif
    return FALSE;
}
