/* Private bridge shared by USER32 and COMCTL32 control painters. */
#pragma once
#include <nova_uxtheme.h>

typedef struct {
    HTHEME (WINAPI *open)(HWND, LPCWSTR, DWORD);
    HRESULT (WINAPI *close)(HANDLE);
    HRESULT (WINAPI *background)(HANDLE, HDC, int, int, const RECT *, const RECT *);
    HRESULT (WINAPI *color)(HANDLE, int, int, int, COLORREF *);
    HRESULT (WINAPI *size)(HANDLE, HDC, int, int, const RECT *, THEMESIZE, SIZE *);
    HRESULT (WINAPI *content)(HANDLE, HDC, int, int, const RECT *, RECT *);
    BOOL (WINAPI *transparent)(HTHEME, int, int);
    HRESULT (WINAPI *parent_background)(HWND, HDC, DWORD, const RECT *);
} NovaControlThemeApi;

USERAPI const NovaControlThemeApi *NovaControlTheme(void);

static inline HANDLE control_theme_open(HWND hwnd, LPCWSTR classes)
{
    const NovaControlThemeApi *api = NovaControlTheme();
    return api ? api->open(hwnd, classes, 0) : NULL;
}

static inline HANDLE control_theme_open_nc(HWND hwnd, LPCWSTR classes)
{
    const NovaControlThemeApi *api = NovaControlTheme();
    return api ? api->open(hwnd, classes, OTD_NONCLIENT) : NULL;
}

static inline void control_theme_close(HANDLE theme)
{
    if (theme) NovaControlTheme()->close(theme);
}

static inline BOOL control_theme_background(HANDLE theme, HDC dc, int part, int state, const RECT *rect)
{
    return theme && SUCCEEDED(NovaControlTheme()->background(theme, dc, part, state, rect, NULL));
}

static inline BOOL control_theme_border(HANDLE theme, HDC dc, int part, int state, const RECT *outer, int thickness)
{
    if (!theme) return FALSE;
    RECT inner = *outer;
    InflateRect(&inner, -thickness, -thickness);
    int saved = SaveDC(dc);
    if (!saved) return FALSE;
    ExcludeClipRect(dc, inner.left, inner.top, inner.right, inner.bottom);
    BOOL drawn = control_theme_background(theme, dc, part, state, outer);
    RestoreDC(dc, saved);
    return drawn;
}

static inline COLORREF control_theme_color(HANDLE theme, int part, int state, int prop, COLORREF fallback)
{
    COLORREF color;
    return theme && SUCCEEDED(NovaControlTheme()->color(theme, part, state, prop, &color)) ? color : fallback;
}

static inline BOOL control_theme_size(HANDLE theme, HDC dc, int part, int state, SIZE *size)
{
    return theme && SUCCEEDED(NovaControlTheme()->size(theme, dc, part, state, NULL, TS_TRUE, size));
}

static inline void control_theme_content(HANDLE theme, HDC dc, int part, int state, const RECT *bounds, RECT *content)
{
    RECT rect;
    if (theme && SUCCEEDED(NovaControlTheme()->content(theme, dc, part, state, bounds, &rect)))
        *content = rect;
}

/* Part and state IDs from the Win32 visual styles schema. */
enum { BP_PUSHBUTTON = 1, BP_RADIOBUTTON, BP_CHECKBOX, BP_GROUPBOX };
enum { PBS_NORMAL = 1, PBS_HOT, PBS_PRESSED, PBS_DISABLED, PBS_DEFAULTED };
enum { CP_DROPDOWNBUTTON = 1, CP_BACKGROUND, CP_TRANSPARENTBACKGROUND, CP_BORDER,
       CP_READONLY, CP_DROPDOWNBUTTONRIGHT };
enum { EP_EDITTEXT = 1, EP_BACKGROUND = 3, EP_EDITBORDER_NOSCROLL = 6,
       EP_EDITBORDER_HSCROLL, EP_EDITBORDER_VSCROLL, EP_EDITBORDER_HVSCROLL };
enum { ETS_NORMAL = 1, ETS_HOT, ETS_SELECTED, ETS_DISABLED, ETS_FOCUSED, ETS_READONLY };
enum { EBS_NORMAL = 1, EBS_HOT, EBS_DISABLED, EBS_FOCUSED, EBS_READONLY };
enum { EPBS_NORMAL = 1, EPBS_HOT, EPBS_FOCUSED, EPBS_DISABLED };
enum { LBCP_BORDER_HSCROLL = 1, LBCP_BORDER_HVSCROLL, LBCP_BORDER_NOSCROLL,
       LBCP_BORDER_VSCROLL, LBCP_ITEM };
enum { LBPSI_HOT = 1, LBPSI_HOTSELECTED, LBPSI_SELECTED, LBPSI_SELECTEDNOTFOCUS };
enum { SBP_ARROWBTN = 1, SBP_THUMBBTNHORZ, SBP_THUMBBTNVERT, SBP_LOWERTRACKHORZ,
       SBP_UPPERTRACKHORZ, SBP_LOWERTRACKVERT, SBP_UPPERTRACKVERT, SBP_GRIPPERHORZ,
       SBP_GRIPPERVERT };
enum { SCRBS_NORMAL = 1, SCRBS_HOT, SCRBS_PRESSED, SCRBS_DISABLED };
enum { ABS_UPNORMAL = 1, ABS_DOWNNORMAL = 5, ABS_LEFTNORMAL = 9, ABS_RIGHTNORMAL = 13 };
enum { MENU_BARBACKGROUND = 7, MENU_BARITEM, MENU_POPUPBACKGROUND, MENU_POPUPBORDERS,
       MENU_POPUPCHECK, MENU_POPUPCHECKBACKGROUND, MENU_POPUPGUTTER, MENU_POPUPITEM,
       MENU_POPUPSEPARATOR, MENU_POPUPSUBMENU };
enum { MBI_NORMAL = 1, MBI_HOT, MBI_PUSHED, MBI_DISABLED, MBI_DISABLEDHOT, MBI_DISABLEDPUSHED };
enum { MPI_NORMAL = 1, MPI_HOT, MPI_DISABLED, MPI_DISABLEDHOT };
enum { PP_BAR = 1, PP_BARVERT, PP_CHUNK, PP_CHUNKVERT, PP_FILL, PP_FILLVERT,
       PP_TRANSPARENTBAR = 11, PP_TRANSPARENTBARVERT };
enum { SP_PANE = 1, SP_GRIPPERPANE, SP_GRIPPER };
enum { SPNP_UP = 1, SPNP_DOWN, SPNP_UPHORZ, SPNP_DOWNHORZ };
enum { TTP_STANDARD = 1, TTP_BALLOON = 3 };
enum { TKP_TRACK = 1, TKP_TRACKVERT, TKP_THUMB, TKP_THUMBBOTTOM, TKP_THUMBTOP,
       TKP_THUMBVERT, TKP_THUMBLEFT, TKP_THUMBRIGHT };
enum { TUS_NORMAL = 1, TUS_HOT, TUS_PRESSED, TUS_FOCUSED, TUS_DISABLED };
enum { TABP_TABITEM = 1, TABP_TABITEMLEFTEDGE, TABP_TABITEMRIGHTEDGE,
       TABP_TABITEMBOTHEDGE, TABP_PANE = 9 };
enum { TIS_NORMAL = 1, TIS_HOT, TIS_SELECTED, TIS_DISABLED, TIS_FOCUSED };
enum { HP_HEADERITEM = 1, HP_HEADERSORTARROW = 4 };
enum { HIS_NORMAL = 1, HIS_HOT, HIS_PRESSED, HIS_SORTEDNORMAL, HIS_SORTEDHOT, HIS_SORTEDPRESSED };
enum { TP_BUTTON = 1, TP_DROPDOWNBUTTON, TP_SPLITBUTTON, TP_SPLITBUTTONDROPDOWN,
       TP_SEPARATOR, TP_SEPARATORVERT, TP_DROPDOWNBUTTONGLYPH };
enum { TS_NORMAL = 1, TS_HOT, TS_PRESSED, TS_DISABLED, TS_CHECKED, TS_HOTCHECKED };
enum { LVP_LISTITEM = 1, TVP_TREEITEM = 1, TVP_GLYPH, TVP_HOTGLYPH = 4 };
enum { ITEM_NORMAL = 1, ITEM_HOT, ITEM_SELECTED, ITEM_DISABLED, ITEM_SELECTEDNOTFOCUS, ITEM_HOTSELECTED };
enum { TMT_FILLCOLOR = 3802, TMT_TEXTCOLOR = 3803 };
