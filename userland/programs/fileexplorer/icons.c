#include "icons.h"
#include <shellapi.h>

HICON ExplorerFileIcon(LPCWSTR path, DWORD attributes, LPCWSTR pack, int size)
{
    (void)pack; /* Native Shell associations and the system icon service own selection. */
    if (!path || !*path) return NULL;

    SHFILEINFOW info = {0};
    UINT flags = SHGFI_ICON | (size <= 16 ? SHGFI_SMALLICON : SHGFI_LARGEICON);
    if (!SHGetFileInfoW(path, attributes, &info, sizeof(info), flags) || !info.hIcon)
        return NULL;
    return info.hIcon; /* Ownership transfers to the caller, which destroys the icon. */
}
