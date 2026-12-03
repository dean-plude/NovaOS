#include "icons.h"
#include <shellapi.h>
#include <wchar.h>
#include <wctype.h>

/* Explorer lists can contain many files with the same registered type. Keep
 * a small process-local cache of generic type icons instead of extracting and
 * retaining one shell icon for every path. Callers still receive their own
 * destroyable HICON copy. */
#define EXPLORER_ICON_CACHE_LIMIT 128
#define EXPLORER_ICON_EXTENSION_CAPACITY 64

typedef struct {
    WCHAR extension[EXPLORER_ICON_EXTENSION_CAPACITY];
    DWORD attributes;
    BOOL small;
    HICON icon;
    ULONGLONG used;
} ExplorerIconCacheEntry;

static SRWLOCK icon_cache_lock = SRWLOCK_INIT;
static ExplorerIconCacheEntry icon_cache[EXPLORER_ICON_CACHE_LIMIT];
static ULONGLONG icon_cache_clock;

static BOOL cache_key(LPCWSTR path, DWORD attributes, int size,
                      WCHAR extension[EXPLORER_ICON_EXTENSION_CAPACITY],
                      DWORD *key_attributes, BOOL *small)
{
    const WCHAR *separator, *suffix;
    SIZE_T length = 0;

    /* Shell namespace paths can represent individual virtual objects and may
     * have object-specific artwork. Preserve their original lookup behavior. */
    if (!path || !*path || (path[0] == L':' && path[1] == L':')) return FALSE;
    /* Physical folders may have customized artwork, and drive roots have
     * distinct icons. Keep Shell's path-specific resolution for them. */
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) return FALSE;

    extension[0] = 0;
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        separator = wcsrchr(path, L'\\');
        const WCHAR *slash = wcsrchr(path, L'/');
        if (!separator || (slash && slash > separator)) separator = slash;
        suffix = wcsrchr(path, L'.');
        if (suffix && (!separator || suffix > separator)) {
            length = wcslen(suffix);
            /* An unusually long suffix is still looked up normally; it is
             * simply excluded from the fixed-size cache key. */
            if (length >= EXPLORER_ICON_EXTENSION_CAPACITY) return FALSE;
            for (SIZE_T i = 0; i <= length; ++i)
                extension[i] = (WCHAR)towlower(suffix[i]);
        }
    }

    /* The shell's type icon selection depends on the extension. Other file
     * attributes do not define a separate registered-type icon. */
    *key_attributes = 0;
    *small = size <= 16;
    return TRUE;
}

static HICON extract_icon(LPCWSTR path, DWORD attributes, BOOL small,
                          BOOL use_file_attributes)
{
    SHFILEINFOW info = {0};
    UINT flags = SHGFI_ICON | (small ? SHGFI_SMALLICON : SHGFI_LARGEICON);
    if (use_file_attributes) flags |= SHGFI_USEFILEATTRIBUTES;
    if (!SHGetFileInfoW(path, attributes, &info, sizeof(info), flags) || !info.hIcon)
        return NULL;
    return info.hIcon;
}

HICON ExplorerFileIcon(LPCWSTR path, DWORD attributes, int size)
{
    WCHAR extension[EXPLORER_ICON_EXTENSION_CAPACITY];
    DWORD key_attributes;
    BOOL small;
    SIZE_T victim = 0;
    ULONGLONG oldest = ~(ULONGLONG)0;
    HICON extracted, result;

    if (!path || !*path) return NULL;
    if (!cache_key(path, attributes, size, extension, &key_attributes, &small))
        return extract_icon(path, attributes, size <= 16, FALSE);

    AcquireSRWLockExclusive(&icon_cache_lock);
    for (SIZE_T i = 0; i < EXPLORER_ICON_CACHE_LIMIT; ++i) {
        ExplorerIconCacheEntry *entry = &icon_cache[i];
        if (entry->icon && entry->attributes == key_attributes &&
            entry->small == small && !lstrcmpiW(entry->extension, extension)) {
            entry->used = ++icon_cache_clock;
            result = CopyIcon(entry->icon);
            ReleaseSRWLockExclusive(&icon_cache_lock);
            return result;
        }
        if (!entry->icon) {
            victim = i;
            oldest = 0;
        } else if (oldest && entry->used < oldest) {
            oldest = entry->used;
            victim = i;
        }
    }

    extracted = extract_icon(path, attributes, small, TRUE);
    if (!extracted) {
        ReleaseSRWLockExclusive(&icon_cache_lock);
        return NULL;
    }

    /* The extracted handle becomes cache-owned. Copy it for the established
     * caller-owned return contract before publishing the entry. */
    result = CopyIcon(extracted);
    if (!result) {
        DestroyIcon(extracted);
        ReleaseSRWLockExclusive(&icon_cache_lock);
        return NULL;
    }
    ExplorerIconCacheEntry *entry = &icon_cache[victim];
    if (entry->icon) DestroyIcon(entry->icon);
    lstrcpynW(entry->extension, extension, EXPLORER_ICON_EXTENSION_CAPACITY);
    entry->attributes = key_attributes;
    entry->small = small;
    entry->icon = extracted;
    entry->used = ++icon_cache_clock;
    ReleaseSRWLockExclusive(&icon_cache_lock);
    return result;
}

void ExplorerFileIconCacheReset(void)
{
    AcquireSRWLockExclusive(&icon_cache_lock);
    for (SIZE_T i = 0; i < EXPLORER_ICON_CACHE_LIMIT; ++i) {
        if (icon_cache[i].icon) DestroyIcon(icon_cache[i].icon);
        icon_cache[i] = (ExplorerIconCacheEntry){0};
    }
    icon_cache_clock = 0;
    ReleaseSRWLockExclusive(&icon_cache_lock);
}
