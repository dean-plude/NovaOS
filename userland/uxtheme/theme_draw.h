#pragma once

#include <nova_uxtheme.h>
#include "theme_model.h"

typedef struct MsThemeDrawCache MsThemeDrawCache;

/* Cache lifetime follows the immutable model. The cache may be shared by paint
 * calls on different threads. */
MsThemeDrawCache *MsThemeDrawCreate(void);
void MsThemeDrawDestroy(MsThemeDrawCache *cache);
HRESULT MsThemeDrawBackground(MsThemeDrawCache *cache, const MsTheme *theme, int cls,
                              UINT dpi, HDC dc, int part, int state, const RECT *bounds,
                              const DTBGOPTS *options, BOOL force_stretch);
HRESULT MsThemeDrawPartSize(MsThemeDrawCache *cache, const MsTheme *theme, int cls,
                            UINT dpi, int part, int state, const RECT *bounds,
                            THEMESIZE kind, SIZE *size, BOOL force_stretch);
BOOL MsThemeDrawIsTransparent(MsThemeDrawCache *cache, const MsTheme *theme, int cls,
                              UINT dpi, int part, int state);
