#pragma once

#include <windows.h>
#include <commctrl.h>

typedef struct ExplorerBreadcrumb ExplorerBreadcrumb;
typedef BOOL (*ExplorerBreadcrumbNavigateFn)(void *context, LPCWSTR path);

/* A native ToolbarWindow32 breadcrumb. Return the result of
 * ExplorerBreadcrumbHandleNotify directly from WM_NOTIFY to claim
 * TBN_DROPDOWN; pass segment WM_COMMAND IDs to ExplorerBreadcrumbHandleCommand. */
ExplorerBreadcrumb *ExplorerBreadcrumbCreate(HWND parent, HINSTANCE instance,
                                               LPCWSTR initial_path,
                                               ExplorerBreadcrumbNavigateFn navigate,
                                               void *context);
void ExplorerBreadcrumbDestroy(ExplorerBreadcrumb *breadcrumb);
void ExplorerBreadcrumbLayout(ExplorerBreadcrumb *breadcrumb, int x, int y,
                              int width, int height);
BOOL ExplorerBreadcrumbSetPath(ExplorerBreadcrumb *breadcrumb, LPCWSTR path);
void ExplorerBreadcrumbSetFont(ExplorerBreadcrumb *breadcrumb, HFONT font);
void ExplorerBreadcrumbRefreshSystemColors(ExplorerBreadcrumb *breadcrumb);
HWND ExplorerBreadcrumbWindow(const ExplorerBreadcrumb *breadcrumb);
BOOL ExplorerBreadcrumbHandleNotify(ExplorerBreadcrumb *breadcrumb, const NMHDR *header);
BOOL ExplorerBreadcrumbHandleCommand(ExplorerBreadcrumb *breadcrumb, int command_id);

#define EXPLORER_BREADCRUMB_COMMAND_BASE 0x5B00
