#ifndef LUCE_EXPLORER_DROP_H
#define LUCE_EXPLORER_DROP_H

#include <windows.h>
#include <objbase.h>

typedef struct ExplorerDropTarget ExplorerDropTarget;

typedef BOOL (*ExplorerDropGetDestination)(void *context, POINTL point, WCHAR path[MAX_PATH]);
typedef void (*ExplorerDropCompleted)(void *context, BOOL succeeded, UINT item_count,
                                      DWORD error);

ExplorerDropTarget *ExplorerDropCreate(HWND window, ExplorerDropGetDestination get_destination,
                                       ExplorerDropCompleted completed, void *context);
void ExplorerDropDestroy(ExplorerDropTarget *target);
DWORD ExplorerDropBeginDrag(const WCHAR (*paths)[MAX_PATH], UINT count);

#endif
