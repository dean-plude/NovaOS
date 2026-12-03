#pragma once

#include "directory.h"

typedef struct GpImage GpImage;

typedef struct {
    GpImage *image;
    HICON icon;
    UINT width, height;
    bool cursor;
    char size[32];
    const char *type;
} ExplorerPreview;

bool ExplorerPreviewIsAurora(void);
void ExplorerPreviewLoad(ExplorerPreview *preview, const ExplorerEntry *entry, LPCWSTR path, LPCWSTR pack);
bool ExplorerPreviewDraw(const ExplorerPreview *preview, HDC dc, RECT card, RECT mark);
void ExplorerPreviewClear(ExplorerPreview *preview);
void ExplorerPreviewShutdown(ExplorerPreview *preview);
