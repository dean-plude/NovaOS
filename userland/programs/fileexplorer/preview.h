#pragma once

#include "directory.h"

typedef struct GpImage GpImage;

typedef struct {
    GpImage *image;
    HICON icon;
    HBITMAP presentation_bitmap;
    HWND bitmap_window, icon_window, type_window, size_window;
    int presentation_width, presentation_height;
    UINT width, height;
    bool cursor;
    char size[32];
    const char *type;
} ExplorerPreview;

void ExplorerPreviewLoad(ExplorerPreview *preview, const ExplorerEntry *entry, LPCWSTR path);
/* Present assets and labels through caller-owned native STATIC controls. */
void ExplorerPreviewPresent(ExplorerPreview *preview, HWND bitmap_window, HWND icon_window,
                            HWND type_window, HWND size_window);
/* True when a decoded image no longer matches the current native preview slot. */
bool ExplorerPreviewPresentationStale(const ExplorerPreview *preview, HWND bitmap_window);
void ExplorerPreviewClear(ExplorerPreview *preview);
void ExplorerPreviewShutdown(ExplorerPreview *preview);
