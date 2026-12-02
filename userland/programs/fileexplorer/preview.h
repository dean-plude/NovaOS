#pragma once

#include "directory.h"

typedef struct GpImage GpImage;

typedef struct {
    GpImage *image;
    HICON icon;
    HBITMAP presentation_bitmap;
    HWND bitmap_window, icon_window, type_window, size_window;
    UINT width, height;
    bool cursor;
    char size[32];
    const char *type;
} ExplorerPreview;

bool ExplorerPreviewIsAurora(void);
void ExplorerPreviewLoad(ExplorerPreview *preview, const ExplorerEntry *entry, LPCWSTR path, LPCWSTR pack);
bool ExplorerPreviewDraw(const ExplorerPreview *preview, HDC dc, RECT card, RECT mark);
/* Present assets and labels through caller-owned native STATIC controls. */
void ExplorerPreviewPresent(ExplorerPreview *preview, HWND bitmap_window, HWND icon_window,
                            HWND type_window, HWND size_window);
void ExplorerPreviewClear(ExplorerPreview *preview);
void ExplorerPreviewShutdown(ExplorerPreview *preview);
