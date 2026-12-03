/* shellapi.h — shell32's program-facing API (the parts NovaOS has) */
#pragma once
#include <windows.h>
#ifdef NOVA_BUILD_SHELL32
#define SHAPI __declspec(dllexport)
#else
#define SHAPI __declspec(dllimport)
#endif
SHAPI void  WINAPI DragAcceptFiles(HWND h, BOOL accept);
SHAPI UINT  WINAPI DragQueryFileW(HDROP drop, UINT i, LPWSTR buf, UINT n);
SHAPI UINT  WINAPI DragQueryFileA(HDROP drop, UINT i, LPSTR buf, UINT n);
SHAPI BOOL  WINAPI DragQueryPoint(HDROP drop, POINT *pt);
SHAPI void  WINAPI DragFinish(HDROP drop);
#define DragQueryFile DragQueryFileW

/* The notification area (the tray beside the clock) */
typedef struct _NOTIFYICONDATAW {
    DWORD cbSize; HWND hWnd; UINT uID, uFlags, uCallbackMessage; HICON hIcon;
    WCHAR szTip[128]; DWORD dwState, dwStateMask; WCHAR szInfo[256];
    union { UINT uTimeout; UINT uVersion; };
    WCHAR szInfoTitle[64]; DWORD dwInfoFlags; GUID guidItem; HICON hBalloonIcon;
} NOTIFYICONDATAW, *PNOTIFYICONDATAW;
typedef struct _NOTIFYICONDATAA {
    DWORD cbSize; HWND hWnd; UINT uID, uFlags, uCallbackMessage; HICON hIcon;
    CHAR szTip[128]; DWORD dwState, dwStateMask; CHAR szInfo[256];
    union { UINT uTimeout; UINT uVersion; };
    CHAR szInfoTitle[64]; DWORD dwInfoFlags; GUID guidItem; HICON hBalloonIcon;
} NOTIFYICONDATAA, *PNOTIFYICONDATAA;
typedef struct _NOTIFYICONIDENTIFIER { DWORD cbSize; HWND hWnd; UINT uID; GUID guidItem; } NOTIFYICONIDENTIFIER, *PNOTIFYICONIDENTIFIER;
#define NOTIFYICONDATAW_V1_SIZE (offsetof(NOTIFYICONDATAW, szTip) + 64 * sizeof(WCHAR))
#define NOTIFYICONDATAA_V1_SIZE (offsetof(NOTIFYICONDATAA, szTip) + 64)
#define NIM_ADD        0
#define NIM_MODIFY     1
#define NIM_DELETE     2
#define NIM_SETFOCUS   3
#define NIM_SETVERSION 4
#define NIF_MESSAGE    0x01
#define NIF_ICON       0x02
#define NIF_TIP        0x04
#define NIF_STATE      0x08
#define NIF_INFO       0x10
#define NIF_GUID       0x20
#define NIF_REALTIME   0x40
#define NIF_SHOWTIP    0x80
#define NIS_HIDDEN     0x01
#define NIS_SHAREDICON 0x02
#define NIIF_NONE      0
#define NIIF_INFO      1
#define NIIF_WARNING   2
#define NIIF_ERROR     3
#define NIN_SELECT           (WM_USER + 0)
#define NIN_KEYSELECT        (WM_USER + 1)
#define NIN_BALLOONSHOW      (WM_USER + 2)
#define NIN_BALLOONHIDE      (WM_USER + 3)
#define NIN_BALLOONTIMEOUT   (WM_USER + 4)
#define NIN_BALLOONUSERCLICK (WM_USER + 5)
#define NOTIFYICON_VERSION   3
#define NOTIFYICON_VERSION_4 4
SHAPI BOOL    WINAPI Shell_NotifyIconW(DWORD msg, PNOTIFYICONDATAW data);
SHAPI BOOL    WINAPI Shell_NotifyIconA(DWORD msg, PNOTIFYICONDATAA data);
SHAPI HRESULT WINAPI Shell_NotifyIconGetRect(const NOTIFYICONIDENTIFIER *id, RECT *r);
#define Shell_NotifyIcon Shell_NotifyIconW
#define NOTIFYICONDATA NOTIFYICONDATAW
