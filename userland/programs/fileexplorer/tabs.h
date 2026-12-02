#pragma once

#include <windows.h>
#include <commctrl.h>

typedef struct ExplorerTabs ExplorerTabs;
typedef BOOL (*ExplorerTabNavigateFn)(void *context, LPCWSTR path);

/* A native TabControl composition that owns a path and bounded navigation
 * history for each tab. The callback asks the application to open that path. */
ExplorerTabs *ExplorerTabsCreate(HWND parent, HINSTANCE instance, LPCWSTR initial_path,
                                 ExplorerTabNavigateFn navigate, void *context);
void ExplorerTabsDestroy(ExplorerTabs *tabs);
void ExplorerTabsLayout(ExplorerTabs *tabs, int x, int y, int width, int height);
void ExplorerTabsSetFont(ExplorerTabs *tabs, HFONT font);
void ExplorerTabsRefreshSystemColors(ExplorerTabs *tabs);
HWND ExplorerTabsWindow(const ExplorerTabs *tabs);
int ExplorerTabsCurrentIndex(const ExplorerTabs *tabs);
BOOL ExplorerTabsGetCurrentPath(const ExplorerTabs *tabs, WCHAR path[MAX_PATH]);
BOOL ExplorerTabsSetCurrentPath(ExplorerTabs *tabs, LPCWSTR path, BOOL remember);
BOOL ExplorerTabsNavigate(ExplorerTabs *tabs, LPCWSTR path);
BOOL ExplorerTabsBack(ExplorerTabs *tabs);
BOOL ExplorerTabsForward(ExplorerTabs *tabs);
BOOL ExplorerTabsCanBack(const ExplorerTabs *tabs);
BOOL ExplorerTabsCanForward(const ExplorerTabs *tabs);
BOOL ExplorerTabsHandleNotify(ExplorerTabs *tabs, const NMHDR *header);
BOOL ExplorerTabsHandleCommand(ExplorerTabs *tabs, int command_id);
BOOL ExplorerTabsDrawItem(ExplorerTabs *tabs, const DRAWITEMSTRUCT *item);

#define EXPLORER_TABS_ID_ADD 0x7f01
#define EXPLORER_TABS_ID_CLOSE 0x7f02
