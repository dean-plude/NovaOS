#ifndef LUCE_SHELL32_RECYCLE_NAMESPACE_H
#define LUCE_SHELL32_RECYCLE_NAMESPACE_H

#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

#define SHELL32_RECYCLE_ID_CHARS 25
#define SHELL32_RECYCLE_ID_CAP 40

/* Private single-item PIDL kinds. Absolute recycle item PIDLs contain a root
 * item followed by an entry item; IEnumIDList returns only the relative entry. */
#define SHELL32_RECYCLE_PIDL_ROOT  0xD1
#define SHELL32_RECYCLE_PIDL_ENTRY 0xD2

SHAPI HRESULT WINAPI Shell32RecycleQuery(LPCWSTR volume_root, BOOL all_volumes,
                                         UINT index, WCHAR entry_id[SHELL32_RECYCLE_ID_CAP],
                                         WCHAR display_name[MAX_PATH],
                                         WCHAR original_path[MAX_PATH],
                                         ULONGLONG *bytes, DWORD *attributes);
SHAPI HRESULT WINAPI Shell32RecyclePayloadPath(LPCWSTR entry_id, WCHAR path[MAX_PATH]);
SHAPI HRESULT WINAPI Shell32RecycleRestore(LPCWSTR entry_id,
                                           LPCWSTR destination_override);

void *Shell32RecycleRootPidl(void);
void *Shell32RecycleEntryPidl(LPCWSTR entry_id);
void *Shell32RecycleAbsoluteEntryPidl(LPCWSTR entry_id);
BOOL Shell32RecycleIsPidl(const void *pidl);
BOOL Shell32RecycleDecodePidl(const void *pidl, BOOL allow_relative,
                              BOOL *is_root, WCHAR entry_id[SHELL32_RECYCLE_ID_CAP]);
HRESULT Shell32RecycleParseDisplayName(LPCWSTR name, void **pidl);
HRESULT Shell32RecycleLookup(LPCWSTR entry_id, WCHAR display_name[MAX_PATH],
                             WCHAR original_path[MAX_PATH], ULONGLONG *bytes,
                             DWORD *attributes);
HRESULT Shell32RecycleCreateContextMenu(BOOL root, UINT count,
                                        LPCWSTR const *entry_ids,
                                        REFIID iid, void **out);

#endif
