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
/* Async history navigation is a two phase operation. Begin peeks at the
 * destination without changing history. Commit is valid only for the same
 * tab activation and unchanged source/history state; cancel discards the
 * outstanding token. Only one history transaction may be outstanding per
 * ExplorerTabs instance. */
BOOL ExplorerTabsBeginBack(ExplorerTabs *tabs, ULONGLONG *token, WCHAR target[MAX_PATH]);
BOOL ExplorerTabsBeginForward(ExplorerTabs *tabs, ULONGLONG *token, WCHAR target[MAX_PATH]);
BOOL ExplorerTabsIsNavigationTokenCurrent(const ExplorerTabs *tabs, ULONGLONG token);
BOOL ExplorerTabsCommitHistoryNavigation(ExplorerTabs *tabs, ULONGLONG token);
void ExplorerTabsCancelHistoryNavigation(ExplorerTabs *tabs, ULONGLONG token);
/* Async tab activation. Begin keeps the current tab active (and restores the
 * native control selection) while returning the target tab path. Commit only
 * selects the target if the initiating active tab and target tab are still
 * unchanged. */
BOOL ExplorerTabsBeginSelect(ExplorerTabs *tabs, int target_index,
                             ULONGLONG *token, WCHAR target[MAX_PATH]);
BOOL ExplorerTabsIsSelectionTokenCurrent(const ExplorerTabs *tabs, ULONGLONG token);
BOOL ExplorerTabsCommitSelect(ExplorerTabs *tabs, ULONGLONG token);
void ExplorerTabsCancelSelect(ExplorerTabs *tabs, ULONGLONG token);
BOOL ExplorerTabsCanBack(const ExplorerTabs *tabs);
BOOL ExplorerTabsCanForward(const ExplorerTabs *tabs);
BOOL ExplorerTabsHandleNotify(ExplorerTabs *tabs, const NMHDR *header);
BOOL ExplorerTabsHandleCommand(ExplorerTabs *tabs, int command_id);
BOOL ExplorerTabsDrawItem(ExplorerTabs *tabs, const DRAWITEMSTRUCT *item);

#define EXPLORER_TABS_ID_ADD 0x7f01
#define EXPLORER_TABS_ID_CLOSE 0x7f02
