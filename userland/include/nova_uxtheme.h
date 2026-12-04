#pragma once

#include <windows.h>

_NOVA_BEGIN

#ifndef UXAPI
#define UXAPI __declspec(dllimport)
#endif

typedef HANDLE HTHEME;
typedef enum { PO_STATE, PO_PART, PO_CLASS, PO_GLOBAL, PO_NOTFOUND } PROPERTYORIGIN;
typedef enum { TS_MIN, TS_TRUE, TS_DRAW } THEMESIZE;
typedef struct { int cxLeftWidth, cxRightWidth, cyTopHeight, cyBottomHeight; } MARGINS;
typedef struct { DWORD dwSize, dwFlags; RECT rcClip; } DTBGOPTS;
#define DTBG_CLIPRECT  0x0001
#define DTBG_DRAWSOLID 0x0002
#define DTBG_OMITBORDER 0x0004
#define DTBG_OMITCONTENT 0x0008
#define DTBG_COMPUTINGREGION 0x0010
#define DTBG_MIRRORDC 0x0020
#define DTBG_NOMIRROR 0x0040
#define DTPB_WINDOWDC 0x0001
#define DTPB_USECTLCOLORSTATIC 0x0002
#define DTPB_USEERASEBKGND 0x0004
#define HTTB_BACKGROUNDSEG         0x0000
#define HTTB_FIXEDBORDER           0x0002
#define HTTB_CAPTION               0x0004
#define HTTB_RESIZINGBORDER_LEFT   0x0010
#define HTTB_RESIZINGBORDER_TOP    0x0020
#define HTTB_RESIZINGBORDER_RIGHT  0x0040
#define HTTB_RESIZINGBORDER_BOTTOM 0x0080
#define HTTB_RESIZINGBORDER       (HTTB_RESIZINGBORDER_LEFT | HTTB_RESIZINGBORDER_TOP | \
                                   HTTB_RESIZINGBORDER_RIGHT | HTTB_RESIZINGBORDER_BOTTOM)
#define HTTB_SIZINGTEMPLATE        0x0100
#define HTTB_SYSTEMSIZINGMARGINS   0x0200
#define OTD_FORCE_RECT_SIZING 1
#define OTD_NONCLIENT 2
#define STAP_ALLOW_NONCLIENT 1
#define STAP_ALLOW_CONTROLS 2
#define STAP_ALLOW_WEBCONTENT 4

typedef int (CALLBACK *DTT_CALLBACK_PROC)(HDC, LPWSTR, int, LPRECT, UINT, LPARAM);
typedef struct {
    DWORD dwSize, dwFlags;
    COLORREF crText, crBorder, crShadow;
    int iTextShadowType;
    POINT ptShadowOffset;
    int iBorderSize, iFontPropId, iColorPropId, iStateId;
    BOOL fApplyOverlay;
    int iGlowSize;
    DTT_CALLBACK_PROC pfnDrawTextCallback;
    LPARAM lParam;
} DTTOPTS;
#define DTT_TEXTCOLOR    (1u << 0)
#define DTT_BORDERCOLOR  (1u << 1)
#define DTT_SHADOWCOLOR  (1u << 2)
#define DTT_SHADOWTYPE   (1u << 3)
#define DTT_SHADOWOFFSET (1u << 4)
#define DTT_BORDERSIZE   (1u << 5)
#define DTT_FONTPROP     (1u << 6)
#define DTT_COLORPROP    (1u << 7)
#define DTT_STATEID      (1u << 8)
#define DTT_CALCRECT     (1u << 9)
#define DTT_APPLYOVERLAY (1u << 10)
#define DTT_GLOWSIZE     (1u << 11)
#define DTT_CALLBACK     (1u << 12)
#define DTT_COMPOSITED   (1u << 13)

UXAPI BOOL WINAPI IsThemeActive(void);
UXAPI BOOL WINAPI IsAppThemed(void);
UXAPI DWORD WINAPI GetThemeAppProperties(void);
UXAPI void WINAPI SetThemeAppProperties(DWORD);
UXAPI HTHEME WINAPI OpenThemeData(HWND, LPCWSTR);
UXAPI HTHEME WINAPI OpenThemeDataEx(HWND, LPCWSTR, DWORD);
UXAPI HTHEME WINAPI OpenThemeDataForDpi(HWND, LPCWSTR, UINT);
UXAPI HTHEME WINAPI GetWindowTheme(HWND);
UXAPI HRESULT WINAPI CloseThemeData(HTHEME);
UXAPI HRESULT WINAPI SetWindowTheme(HWND, LPCWSTR, LPCWSTR);
UXAPI HRESULT WINAPI EnableTheming(BOOL);
UXAPI BOOL WINAPI IsThemePartDefined(HTHEME, int, int);
UXAPI BOOL WINAPI IsThemeBackgroundPartiallyTransparent(HTHEME, int, int);
UXAPI HRESULT WINAPI DrawThemeBackground(HTHEME, HDC, int, int, const RECT *, const RECT *);
UXAPI HRESULT WINAPI DrawThemeBackgroundEx(HTHEME, HDC, int, int, const RECT *, const DTBGOPTS *);
UXAPI HRESULT WINAPI DrawThemeIcon(HTHEME, HDC, int, int, const RECT *, HANDLE, int);
UXAPI HRESULT WINAPI DrawThemeParentBackground(HWND, HDC, const RECT *);
UXAPI HRESULT WINAPI DrawThemeParentBackgroundEx(HWND, HDC, DWORD, const RECT *);
UXAPI HRESULT WINAPI DrawThemeText(HTHEME, HDC, int, int, LPCWSTR, int, DWORD, DWORD, const RECT *);
UXAPI HRESULT WINAPI DrawThemeTextEx(HTHEME, HDC, int, int, LPCWSTR, int, DWORD, RECT *, const DTTOPTS *);
UXAPI HRESULT WINAPI GetThemeBackgroundContentRect(HTHEME, HDC, int, int, const RECT *, RECT *);
UXAPI HRESULT WINAPI GetThemeBackgroundExtent(HTHEME, HDC, int, int, const RECT *, RECT *);
UXAPI HRESULT WINAPI GetThemeBackgroundRegion(HTHEME, HDC, int, int, const RECT *, HRGN *);
UXAPI HRESULT WINAPI HitTestThemeBackground(HTHEME, HDC, int, int, DWORD, const RECT *,
                                            HRGN, POINT, WORD *);
UXAPI HRESULT WINAPI GetThemePartSize(HTHEME, HDC, int, int, const RECT *, THEMESIZE, SIZE *);
UXAPI HRESULT WINAPI GetThemeTextExtent(HTHEME, HDC, int, int, LPCWSTR, int, DWORD, const RECT *, RECT *);
UXAPI HRESULT WINAPI GetThemeTextMetrics(HTHEME, HDC, int, int, TEXTMETRICW *);
UXAPI HRESULT WINAPI GetThemeFont(HTHEME, HDC, int, int, int, LOGFONTW *);
UXAPI HRESULT WINAPI GetThemeColor(HTHEME, int, int, int, COLORREF *);
UXAPI HRESULT WINAPI GetThemeInt(HTHEME, int, int, int, int *);
UXAPI HRESULT WINAPI GetThemeBool(HTHEME, int, int, int, BOOL *);
UXAPI HRESULT WINAPI GetThemeEnumValue(HTHEME, int, int, int, int *);
UXAPI HRESULT WINAPI GetThemeMetric(HTHEME, HDC, int, int, int, int *);
UXAPI HRESULT WINAPI GetThemePosition(HTHEME, int, int, int, POINT *);
UXAPI HRESULT WINAPI GetThemeRect(HTHEME, int, int, int, RECT *);
UXAPI HRESULT WINAPI GetThemeMargins(HTHEME, HDC, int, int, int, const RECT *, MARGINS *);
UXAPI HRESULT WINAPI GetThemeString(HTHEME, int, int, int, LPWSTR, int);
UXAPI HRESULT WINAPI GetThemeFilename(HTHEME, int, int, int, LPWSTR, int);
UXAPI HRESULT WINAPI GetThemePropertyOrigin(HTHEME, int, int, int, PROPERTYORIGIN *);
UXAPI COLORREF WINAPI GetThemeSysColor(HTHEME, int);
UXAPI HBRUSH WINAPI GetThemeSysColorBrush(HTHEME, int);
UXAPI HRESULT WINAPI GetCurrentThemeName(LPWSTR, int, LPWSTR, int, LPWSTR, int);

_NOVA_END
