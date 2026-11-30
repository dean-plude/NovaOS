#pragma once

#include <shellapi.h>

/* The desktop's Terminal launcher starts in Documents. A Terminal opened
 * by another program keeps the working directory supplied by that caller. */
static inline void ExplorerSetLaunchDirectory(SHELLEXECUTEINFOW *request, WCHAR directory[MAX_PATH])
{
    if (!request->lpDirectory && !request->lpParameters &&
        !lstrcmpiW(request->lpFile, L"C:\\Windows\\System32\\terminal.exe") &&
        SUCCEEDED(SHGetFolderPathW(request->hwnd, CSIDL_PERSONAL, NULL, 0, directory)))
        request->lpDirectory = directory;
}
