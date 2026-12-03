#pragma once

#include <nova_uxtheme.h>

_NOVA_BEGIN

/* Session selection. NULL color and size select the model defaults. An empty
 * file name restores classic rendering. */
UXAPI HRESULT WINAPI NovaApplyTheme(LPCWSTR path, const char *color, const char *size);
UXAPI ULONGLONG WINAPI NovaThemeGeneration(void);
UXAPI void WINAPI NovaThemeRefresh(void);
UXAPI void WINAPI NovaThemeWindowDestroyed(HWND window);

/* USER32 and COMCTL32 paint without replacing an app-owned window handle. */
UXAPI HTHEME WINAPI NovaOpenControlThemeData(HWND window, LPCWSTR classes, DWORD flags);

_NOVA_END
