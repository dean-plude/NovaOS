#include "icons.h"
#include "../explorer/icon_set.h"
#include <shellapi.h>
#include <wchar.h>

typedef BOOL (CALLBACK *ResourceNameProc)(HMODULE, LPCWSTR, LPWSTR, LONG_PTR);
WINBASEAPI BOOL WINAPI EnumResourceNamesW(HMODULE, LPCWSTR, ResourceNameProc, LONG_PTR);

typedef struct { int size; HICON icon; } IconResource;

static BOOL CALLBACK load_group_icon(HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR value)
{
    (void)type;
    IconResource *result = (IconResource *)value;
    result->icon = LoadImageW(module, name, IMAGE_ICON, result->size, result->size, 0);
    return !result->icon;
}

static HICON executable_icon(LPCWSTR path, int size)
{
    HMODULE module = LoadLibraryExW(path, NULL, LOAD_LIBRARY_AS_DATAFILE);
    if (!module) return NULL;
    IconResource result = {.size = size};
    EnumResourceNamesW(module, RT_GROUP_ICON, load_group_icon, (LONG_PTR)&result);
    FreeLibrary(module);
    return result.icon;
}

static LPCWSTR folder_art(LPCWSTR path)
{
    static const struct { LPCWSTR folder, asset; } folders[] = {
        {L"C:\\Documents", SHELL_ICON_BEAM_DIR L"\\folder-documents.ico"},
        {L"C:\\Downloads", SHELL_ICON_BEAM_DIR L"\\folder-downloads.ico"},
        {L"C:\\Pictures", SHELL_ICON_BEAM_DIR L"\\folder-pictures.ico"},
        {L"C:\\Projects", SHELL_ICON_BEAM_DIR L"\\folder-projects.ico"},
    };
    for (unsigned i = 0; i < ARRAYSIZE(folders); ++i)
        if (!lstrcmpiW(path, folders[i].folder)) return folders[i].asset;
    return SHELL_ICON_BEAM_DIR L"\\folder.ico";
}

HICON ExplorerFileIcon(LPCWSTR path, DWORD attributes, LPCWSTR pack, int size)
{
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) return ShellIconSetStock(pack, folder_art(path), size);

    LPCWSTR extension = wcsrchr(path, L'.');
    LPCWSTR separator = wcsrchr(path, L'\\');
    if (extension && (!separator || extension > separator)) {
        HICON icon = NULL;
        if (!lstrcmpiW(extension, L".ico") || !lstrcmpiW(extension, L".png"))
            icon = ShellIconSetFile(path, size);
        else if (!lstrcmpiW(extension, L".exe") || !lstrcmpiW(extension, L".dll"))
            icon = executable_icon(path, size);
        if (icon) return icon;
        if (!lstrcmpiW(extension, L".exe")) {
            SHFILEINFOW file;
            if (SHGetFileInfoW(path, attributes, &file, sizeof(file), SHGFI_ICON) && file.hIcon)
                return file.hIcon;
        }
    }
    return ShellIconSetStock(pack, SHELL_ICON_BEAM_DIR L"\\file.ico", size);
}
