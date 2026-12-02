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

typedef struct _SHELLEXECUTEINFOW {
    DWORD cbSize;
    ULONG fMask;
    HWND hwnd;
    LPCWSTR lpVerb, lpFile, lpParameters, lpDirectory;
    int nShow;
    HINSTANCE hInstApp;
    void *lpIDList;
    LPCWSTR lpClass;
    HKEY hkeyClass;
    DWORD dwHotKey;
    union { HANDLE hIcon; HANDLE hMonitor; };
    HANDLE hProcess;
} SHELLEXECUTEINFOW, *LPSHELLEXECUTEINFOW;

#define SEE_MASK_IDLIST         0x00000004
#define SEE_MASK_NOCLOSEPROCESS 0x00000040
SHAPI BOOL WINAPI ShellExecuteExW(LPSHELLEXECUTEINFOW info);
SHAPI HRESULT WINAPI SHGetFolderPathW(HWND hwnd, int csidl, HANDLE token, DWORD flags, LPWSTR path);

typedef struct _SHFILEOPSTRUCTW {
    HWND hwnd;
    UINT wFunc;
    LPCWSTR pFrom;
    LPCWSTR pTo;
    WORD fFlags;
    BOOL fAnyOperationsAborted;
    LPVOID hNameMappings;
    LPCWSTR lpszProgressTitle;
} SHFILEOPSTRUCTW, *LPSHFILEOPSTRUCTW;

typedef struct _SHFILEOPSTRUCTA {
    HWND hwnd;
    UINT wFunc;
    LPCSTR pFrom;
    LPCSTR pTo;
    WORD fFlags;
    BOOL fAnyOperationsAborted;
    LPVOID hNameMappings;
    LPCSTR lpszProgressTitle;
} SHFILEOPSTRUCTA, *LPSHFILEOPSTRUCTA;

#define FO_MOVE   0x0001
#define FO_COPY   0x0002
#define FO_DELETE 0x0003
#define FO_RENAME 0x0004
#define CFSTR_PREFERREDDROPEFFECT L"Preferred DropEffect"
#define FOF_MULTIDESTFILES       0x0001
#define FOF_CONFIRMMOUSE         0x0002
#define FOF_SILENT               0x0004
#define FOF_RENAMEONCOLLISION    0x0008
#define FOF_NOCONFIRMATION       0x0010
#define FOF_WANTMAPPINGHANDLE    0x0020
#define FOF_ALLOWUNDO            0x0040
#define FOF_FILESONLY            0x0080
#define FOF_SIMPLEPROGRESS       0x0100
#define FOF_NOCONFIRMMKDIR       0x0200
#define FOF_NOERRORUI            0x0400
#define FOF_NOCOPYSECURITYATTRIBS 0x0800
#define FOF_NORECURSION          0x1000
#define FOF_NO_CONNECTED_ELEMENTS 0x2000
#define FOF_WANTNUKEWARNING      0x4000
#define FOF_NORECURSEREPARSE     0x8000

typedef struct _SHQUERYRBINFO {
    DWORD cbSize;
    ULONGLONG i64Size;
    ULONGLONG i64NumItems;
} SHQUERYRBINFO, *LPSHQUERYRBINFO;

#define SHERB_NOCONFIRMATION 0x00000001
#define SHERB_NOPROGRESSUI   0x00000002
#define SHERB_NOSOUND        0x00000004

SHAPI HRESULT WINAPI SHQueryRecycleBinA(LPCSTR root, LPSHQUERYRBINFO info);
SHAPI HRESULT WINAPI SHQueryRecycleBinW(LPCWSTR root, LPSHQUERYRBINFO info);
SHAPI HRESULT WINAPI SHEmptyRecycleBinA(HWND owner, LPCSTR root, DWORD flags);
SHAPI HRESULT WINAPI SHEmptyRecycleBinW(HWND owner, LPCWSTR root, DWORD flags);
#ifdef UNICODE
#define SHQueryRecycleBin SHQueryRecycleBinW
#define SHEmptyRecycleBin SHEmptyRecycleBinW
#else
#define SHQueryRecycleBin SHQueryRecycleBinA
#define SHEmptyRecycleBin SHEmptyRecycleBinA
#endif

SHAPI int WINAPI SHFileOperationW(LPSHFILEOPSTRUCTW op);
SHAPI int WINAPI SHFileOperationA(LPSHFILEOPSTRUCTA op);
#define SHFileOperation SHFileOperationW

#define CSIDL_PERSONAL 0x0005
#define CSIDL_RECENT 0x0008
#define CSIDL_FLAG_CREATE 0x8000
#define SHARD_PATHA 0x00000002
#define SHARD_PATHW 0x00000003
SHAPI void WINAPI SHAddToRecentDocs(UINT flags, LPCVOID path);

/* Desktop app bars. The native structure follows the caller's pointer size. */
typedef struct _AppBarData {
    DWORD cbSize;
    HWND hWnd;
    UINT uCallbackMessage;
    UINT uEdge;
    RECT rc;
    LPARAM lParam;
} APPBARDATA, *PAPPBARDATA;

#define ABM_NEW          0x00000000
#define ABM_REMOVE       0x00000001
#define ABM_QUERYPOS     0x00000002
#define ABM_SETPOS       0x00000003
#define ABM_GETSTATE     0x00000004
#define ABM_GETTASKBARPOS 0x00000005
#define ABM_ACTIVATE     0x00000006
#define ABM_GETAUTOHIDEBAR 0x00000007
#define ABM_SETAUTOHIDEBAR 0x00000008
#define ABM_WINDOWPOSCHANGED 0x00000009

#define ABE_LEFT   0
#define ABE_TOP    1
#define ABE_RIGHT  2
#define ABE_BOTTOM 3
#define ABN_POSCHANGED 0x00000001
#define ABN_FULLSCREENAPP 0x00000002

SHAPI UINT_PTR WINAPI SHAppBarMessage(DWORD message, PAPPBARDATA data);

typedef struct _SHFILEINFOW {
    HICON hIcon;
    int iIcon;
    DWORD dwAttributes;
    WCHAR szDisplayName[MAX_PATH];
    WCHAR szTypeName[80];
} SHFILEINFOW;
typedef struct _SHFILEINFOA {
    HICON hIcon;
    int iIcon;
    DWORD dwAttributes;
    char szDisplayName[MAX_PATH];
    char szTypeName[80];
} SHFILEINFOA;

#define SHGFI_ICON 0x00000100
#define SHGFI_LARGEICON 0x00000000
#define SHGFI_SMALLICON 0x00000001
#define SHGFI_USEFILEATTRIBUTES 0x00000010
#define SHGFI_TYPENAME 0x00000400
#define SHGSI_ICON              0x00000100
#define SHGSI_SYSICONINDEX      0x00004000
#define SHGSI_LINKOVERLAY       0x00008000
#define SHGSI_SELECTED          0x00010000
#define SHGSI_ICONLOCATION     0x00000000
#define SHGSI_LARGEICON         0x00000000
#define SHGSI_SMALLICON         0x00000001
#define SHGSI_SHELLICONSIZE     0x00000004

typedef enum _SHSTOCKICONID {
    SIID_INVALID = -1,
    SIID_DOCNOASSOC = 0,
    SIID_DOCASSOC = 1,
    SIID_APPLICATION = 2,
    SIID_FOLDER = 3,
    SIID_FOLDEROPEN = 4,
    SIID_DRIVEFIXED = 8,
    SIID_WORLD = 13,
    SIID_MYNETWORK = 17,
    SIID_RECYCLER = 31,
    SIID_RECYCLERFULL = 32,
    SIID_RENAME = 83,
    SIID_DELETE = 84,
    SIID_DESKTOPPC = 94,
    /* LuceOS shell glyphs used by native Explorer view-switch controls. */
    SIID_NOVA_VIEW_LIST = 179,
    SIID_NOVA_VIEW_DETAILS = 180,
    SIID_NOVA_MORE = 181,
    SIID_NOVA_MENU = 182,
    SIID_NOVA_DOWNLOAD = 183,
    SIID_NOVA_DOCUMENT = 184,
    SIID_NOVA_PICTURE = 185,
    SIID_NOVA_PLUS = 186,
    SIID_NOVA_CUT = 187,
    SIID_NOVA_COPY = 188,
    SIID_NOVA_PASTE = 189,
    SIID_NOVA_SEARCH = 190,
    SIID_MAX_ICONS = 191
} SHSTOCKICONID;

typedef struct _SHSTOCKICONINFO {
    DWORD cbSize;
    HICON hIcon;
    int iSysImageIndex;
    int iIcon;
    WCHAR szPath[MAX_PATH];
} SHSTOCKICONINFO;

SHAPI HRESULT WINAPI SHGetStockIconInfo(SHSTOCKICONID id, UINT flags, SHSTOCKICONINFO *info);
SHAPI HICON WINAPI ExtractIconW(HINSTANCE instance, LPCWSTR file, UINT index);
SHAPI UINT WINAPI ExtractIconExA(LPCSTR file, int index, HICON *large, HICON *small, UINT icon_count);
SHAPI UINT WINAPI ExtractIconExW(LPCWSTR file, int index, HICON *large, HICON *small, UINT icon_count);
SHAPI DWORD_PTR WINAPI SHGetFileInfoW(LPCWSTR path, DWORD attributes, SHFILEINFOW *info, UINT size, UINT flags);
SHAPI DWORD_PTR WINAPI SHGetFileInfoA(LPCSTR path, DWORD attributes, SHFILEINFOA *info, UINT size, UINT flags);
#ifdef UNICODE
#define ExtractIconEx ExtractIconExW
#else
#define ExtractIconEx ExtractIconExA
#endif

/* Filesystem property-store requests use the canonical Shell entry point. */
typedef enum _GETPROPERTYSTOREFLAGS {
    GPS_DEFAULT = 0x00000000,
    GPS_HANDLERPROPERTIESONLY = 0x00000001,
    GPS_READWRITE = 0x00000002,
    GPS_TEMPORARY = 0x00000004,
    GPS_FASTPROPERTIESONLY = 0x00000008,
    GPS_OPENSLOWITEM = 0x00000010,
    GPS_DELAYCREATION = 0x00000020,
    GPS_BESTEFFORT = 0x00000040,
    GPS_NO_OPLOCK = 0x00000080,
    GPS_PREFERQUERYPROPERTIES = 0x00000100,
    GPS_EXTRINSICPROPERTIES = 0x00000200,
    GPS_EXTRINSICPROPERTIESONLY = 0x00000400,
    GPS_VOLATILEPROPERTIES = 0x00000800,
    GPS_VOLATILEPROPERTIESONLY = 0x00001000,
    GPS_MASK_VALID = 0x00001fff
} GETPROPERTYSTOREFLAGS;
SHAPI HRESULT WINAPI SHGetPropertyStoreFromParsingName(LPCWSTR path, void *bind_context,
                                                        GETPROPERTYSTOREFLAGS flags,
                                                        REFIID riid, void **store);
