/* shobjidl.h — public shell object interfaces used by native applications. */
#pragma once

#include <objbase.h>

DEFINE_GUID(IID_IContextMenu, 0x000214e4, 0x0000, 0x0000,
            0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);

#define CMF_NORMAL       0x00000000
#define CMF_DEFAULTONLY  0x00000001
#define CMF_VERBSONLY    0x00000002
#define CMF_EXPLORE      0x00000004
#define CMF_NOVERBS      0x00000008

#define GCS_VERBA        0x00000000
#define GCS_HELPTEXTA    0x00000001
#define GCS_VALIDATEA    0x00000002
#define GCS_VERBW        0x00000004
#define GCS_HELPTEXTW    0x00000005
#define GCS_VALIDATEW    0x00000006

#define CMIC_MASK_HOTKEY 0x00000020
#define CMIC_MASK_FLAG_NO_UI 0x00000400
#define CMIC_MASK_UNICODE 0x00004000

typedef struct _CMINVOKECOMMANDINFO {
    DWORD cbSize;
    DWORD fMask;
    HWND hwnd;
    LPCSTR lpVerb;
    LPCSTR lpParameters;
    LPCSTR lpDirectory;
    int nShow;
    DWORD dwHotKey;
    HANDLE hIcon;
} CMINVOKECOMMANDINFO, *LPCMINVOKECOMMANDINFO;

typedef struct _CMINVOKECOMMANDINFOEX {
    DWORD cbSize;
    DWORD fMask;
    HWND hwnd;
    LPCSTR lpVerb;
    LPCSTR lpParameters;
    LPCSTR lpDirectory;
    int nShow;
    DWORD dwHotKey;
    HANDLE hIcon;
    LPCSTR lpTitle;
    LPCWSTR lpVerbW;
    LPCWSTR lpParametersW;
    LPCWSTR lpDirectoryW;
    LPCWSTR lpTitleW;
    POINT ptInvoke;
} CMINVOKECOMMANDINFOEX, *LPCMINVOKECOMMANDINFOEX;

typedef struct IContextMenu IContextMenu;
typedef struct IContextMenuVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(IContextMenu *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(IContextMenu *);
    ULONG (STDMETHODCALLTYPE *Release)(IContextMenu *);
    HRESULT (STDMETHODCALLTYPE *QueryContextMenu)(IContextMenu *, HMENU, UINT, UINT, UINT, UINT);
    HRESULT (STDMETHODCALLTYPE *InvokeCommand)(IContextMenu *, LPCMINVOKECOMMANDINFO);
    HRESULT (STDMETHODCALLTYPE *GetCommandString)(IContextMenu *, UINT_PTR, UINT, UINT *, LPSTR, UINT);
} IContextMenuVtbl;

struct IContextMenu { const IContextMenuVtbl *lpVtbl; };

