/*
 * sfc.dll — Windows File Protection's questions an installer asks before it
 * replaces a system file.  A file is protected when NovaOS's own build put
 * it in the Windows folder: a library there that exists and carries no
 * version resource (the files an installer brings always have one).  An
 * installer then leaves NovaOS's file in place, as it would on Windows.
 * The DirectX End-User Runtimes' setup loads this before it installs.
 * Written for NovaOS from the documented interface.
 */
#include <windows.h>

#define SFC __declspec(dllexport)

/* Whether @path has a version resource */
static BOOL has_version(const WCHAR *path)
{
    HMODULE m = LoadLibraryExW(path, NULL, LOAD_LIBRARY_AS_DATAFILE);
    if (!m) return TRUE;                        /* (not a library: nothing to protect) */
    BOOL yes = FindResourceW(m, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16)) != NULL;
    FreeLibrary(m);
    return yes;
}

/* -----------------------------------------------------------------------
 * SfcIsFileProtected: whether @name is one of NovaOS's own system files
 * ----------------------------------------------------------------------- */
SFC BOOL WINAPI SfcIsFileProtected(HANDLE rpc, LPCWSTR name)
{
    (void)rpc;
    WCHAR full[MAX_PATH], win[MAX_PATH];
    if (!name || !GetFullPathNameW(name, MAX_PATH, full, NULL)) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    UINT n = GetWindowsDirectoryW(win, MAX_PATH);
    int k = lstrlenW(full);
    BOOL library = k > 4 && (!lstrcmpiW(full + k - 4, L".dll") || !lstrcmpiW(full + k - 4, L".exe") ||
                             !lstrcmpiW(full + k - 4, L".sys"));
    if (n && n < MAX_PATH && library &&
        CompareStringW(LOCALE_INVARIANT, NORM_IGNORECASE, full, (int)n, win, (int)n) == CSTR_EQUAL &&
        GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES && !has_version(full))
        return TRUE;
    SetLastError(ERROR_FILE_NOT_FOUND);
    return FALSE;
}

/* SfcIsKeyProtected: no registry key is protected */
SFC BOOL WINAPI SfcIsKeyProtected(HKEY key, LPCWSTR sub, REGSAM sam)
{
    (void)key; (void)sub; (void)sam;
    SetLastError(ERROR_FILE_NOT_FOUND);
    return FALSE;
}

/* SfcGetNextProtectedFile: the list is not kept, so it is empty */
SFC BOOL WINAPI SfcGetNextProtectedFile(HANDLE rpc, void *data)
{
    (void)rpc; (void)data;
    SetLastError(ERROR_NO_MORE_FILES);
    return FALSE;
}

/* SfcConnectToServer / SfcClose: a handle that the calls above ignore */
SFC HANDLE WINAPI SfcConnectToServer(LPCWSTR server)
{
    (void)server;
    return (HANDLE)1;
}

SFC void WINAPI SfcClose(HANDLE rpc)
{
    (void)rpc;
}

/* SRSetRestorePoint(A/W): System Restore is off, as an installer finds it
 * on a Windows machine with it turned off, and goes on without a point */
typedef struct { DWORD nStatus; INT64 llSequenceNumber; } STATEMGRSTATUS_;
#ifndef ERROR_SERVICE_DISABLED
#define ERROR_SERVICE_DISABLED 1058L
#endif

static BOOL no_restore(void *status)
{
    STATEMGRSTATUS_ *st = status;
    if (st) { st->nStatus = ERROR_SERVICE_DISABLED; st->llSequenceNumber = 0; }
    SetLastError(ERROR_SERVICE_DISABLED);
    return FALSE;
}

SFC BOOL WINAPI SRSetRestorePoint(void *info, void *status) { (void)info; return no_restore(status); }
SFC BOOL WINAPI SRSetRestorePointA(void *info, void *status) { (void)info; return no_restore(status); }
SFC BOOL WINAPI SRSetRestorePointW(void *info, void *status) { (void)info; return no_restore(status); }
