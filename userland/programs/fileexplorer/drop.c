#include "drop.h"

#include <shellapi.h>
#include <stdint.h>
#include <wchar.h>

#define EXPLORER_DROP_LIMIT 512u

struct ExplorerDropTarget {
    IDropTarget iface;
    LONG references;
    HWND window;
    ExplorerDropGetDestination get_destination;
    ExplorerDropCompleted completed;
    void *context;
};

typedef struct ExplorerDropData {
    IDataObject iface;
    LONG references;
    HGLOBAL files;
} ExplorerDropData;

typedef struct ExplorerDropSource {
    IDropSource iface;
    LONG references;
} ExplorerDropSource;

typedef struct ExplorerDropFormats {
    IEnumFORMATETC iface;
    LONG references;
    BOOL exhausted;
} ExplorerDropFormats;

static ExplorerDropTarget *target_from_interface(IDropTarget *iface)
{
    return (ExplorerDropTarget *)iface;
}

static HRESULT STDMETHODCALLTYPE drop_query_interface(IDropTarget *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_IDropTarget))
        return E_NOINTERFACE;
    *out = iface;
    iface->lpVtbl->AddRef(iface);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE drop_add_ref(IDropTarget *iface)
{
    return (ULONG)InterlockedIncrement(&target_from_interface(iface)->references);
}

static ULONG STDMETHODCALLTYPE drop_release(IDropTarget *iface)
{
    ExplorerDropTarget *target = target_from_interface(iface);
    LONG references = InterlockedDecrement(&target->references);
    if (!references) HeapFree(GetProcessHeap(), 0, target);
    return (ULONG)references;
}

static BOOL is_file_drop(IDataObject *data)
{
    FORMATETC format = {
        .cfFormat = CF_HDROP,
        .dwAspect = DVASPECT_CONTENT,
        .lindex = -1,
        .tymed = TYMED_HGLOBAL,
    };
    return data && SUCCEEDED(data->lpVtbl->QueryGetData(data, &format));
}

static DWORD choose_effect(DWORD keys, DWORD offered)
{
    DWORD available = offered & (DROPEFFECT_COPY | DROPEFFECT_MOVE);
    if (keys & MK_CONTROL) {
        if (available & DROPEFFECT_COPY) return DROPEFFECT_COPY;
        return DROPEFFECT_NONE;
    }
    if (keys & MK_SHIFT) {
        if (available & DROPEFFECT_MOVE) return DROPEFFECT_MOVE;
        return DROPEFFECT_NONE;
    }
    if (offered & DROPEFFECT_MOVE) return DROPEFFECT_MOVE;
    if (offered & DROPEFFECT_COPY) return DROPEFFECT_COPY;
    return DROPEFFECT_NONE;
}

static BOOL destination_is_available(ExplorerDropTarget *target, POINTL point)
{
    WCHAR path[MAX_PATH];
    if (!target->get_destination ||
        !target->get_destination(target->context, point, path) || !path[0])
        return FALSE;
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

static HRESULT STDMETHODCALLTYPE drop_enter(IDropTarget *iface, IDataObject *data, DWORD keys,
                                            POINTL point, DWORD *effect)
{
    (void)point;
    if (!effect) return E_POINTER;
    DWORD offered = *effect;
    *effect = DROPEFFECT_NONE;
    ExplorerDropTarget *target = target_from_interface(iface);
    if (!is_file_drop(data) || !destination_is_available(target, point)) return S_OK;
    *effect = choose_effect(keys, offered);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE drop_over(IDropTarget *iface, DWORD keys, POINTL point,
                                            DWORD *effect)
{
    (void)point;
    if (!effect) return E_POINTER;
    *effect = destination_is_available(target_from_interface(iface), point)
                  ? choose_effect(keys, *effect)
                  : DROPEFFECT_NONE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE drop_leave(IDropTarget *iface)
{
    (void)iface;
    return S_OK;
}

static WCHAR *collect_drop_paths(HDROP files, UINT *item_count)
{
    *item_count = 0;
    UINT count = DragQueryFileW(files, (UINT)-1, NULL, 0);
    if (!count || count > EXPLORER_DROP_LIMIT) return NULL;

    SIZE_T chars = 1; /* final second NUL after the last path */
    for (UINT i = 0; i < count; ++i) {
        UINT length = DragQueryFileW(files, i, NULL, 0);
        if (!length || length >= MAX_PATH || chars > SIZE_MAX - (SIZE_T)length - 1)
            return NULL;
        chars += (SIZE_T)length + 1;
    }
    if (chars > SIZE_MAX / sizeof(WCHAR)) return NULL;
    WCHAR *paths = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, chars * sizeof(WCHAR));
    if (!paths) return NULL;

    SIZE_T offset = 0;
    for (UINT i = 0; i < count; ++i) {
        UINT length = DragQueryFileW(files, i, NULL, 0);
        if (!length || length >= MAX_PATH || offset + length + 1 >= chars ||
            DragQueryFileW(files, i, paths + offset, length + 1) != length) {
            HeapFree(GetProcessHeap(), 0, paths);
            return NULL;
        }
        offset += (SIZE_T)length + 1;
    }
    *item_count = count;
    return paths;
}

static HRESULT STDMETHODCALLTYPE drop_perform(IDropTarget *iface, IDataObject *data, DWORD keys,
                                              POINTL point, DWORD *effect)
{
    (void)point;
    if (!effect) return E_POINTER;
    DWORD offered = *effect;
    *effect = DROPEFFECT_NONE;
    ExplorerDropTarget *target = target_from_interface(iface);
    DWORD chosen = choose_effect(keys, offered);
    WCHAR destination[MAX_PATH] = {0};
    if (!chosen || !is_file_drop(data) || !target->get_destination ||
        !target->get_destination(target->context, point, destination) || !destination[0])
        return S_OK;

    FORMATETC format = {
        .cfFormat = CF_HDROP,
        .dwAspect = DVASPECT_CONTENT,
        .lindex = -1,
        .tymed = TYMED_HGLOBAL,
    };
    STGMEDIUM medium = {0};
    HRESULT result = data->lpVtbl->GetData(data, &format, &medium);
    if (FAILED(result)) return S_OK;

    UINT count = 0;
    WCHAR *sources = medium.tymed == TYMED_HGLOBAL
                         ? collect_drop_paths((HDROP)medium.hGlobal, &count)
                         : NULL;
    ReleaseStgMedium(&medium);
    if (!sources) {
        if (target->completed) target->completed(target->context, FALSE, 0, ERROR_INVALID_DATA);
        return S_OK;
    }

    SHFILEOPSTRUCTW operation = {
        .hwnd = target->window,
        .wFunc = chosen == DROPEFFECT_MOVE ? FO_MOVE : FO_COPY,
        .pFrom = sources,
        .pTo = destination,
        .fFlags = FOF_NOERRORUI,
    };
    int error = SHFileOperationW(&operation);
    BOOL succeeded = error == 0 && !operation.fAnyOperationsAborted;
    if (target->completed)
        target->completed(target->context, succeeded, count,
                          succeeded ? ERROR_SUCCESS : (error ? (DWORD)error : ERROR_CANCELLED));
    HeapFree(GetProcessHeap(), 0, sources);
    if (succeeded) *effect = chosen;
    return S_OK;
}

static const IDropTargetVtbl drop_vtable = {
    drop_query_interface,
    drop_add_ref,
    drop_release,
    drop_enter,
    drop_over,
    drop_leave,
    drop_perform,
};

static HRESULT STDMETHODCALLTYPE data_query_interface(IDataObject *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_IDataObject))
        return E_NOINTERFACE;
    *out = iface;
    iface->lpVtbl->AddRef(iface);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE data_add_ref(IDataObject *iface)
{
    return (ULONG)InterlockedIncrement(&((ExplorerDropData *)iface)->references);
}

static ULONG STDMETHODCALLTYPE data_release(IDataObject *iface)
{
    ExplorerDropData *data = (ExplorerDropData *)iface;
    LONG references = InterlockedDecrement(&data->references);
    if (!references) {
        GlobalFree(data->files);
        HeapFree(GetProcessHeap(), 0, data);
    }
    return (ULONG)references;
}

static BOOL supports_hdrop(const FORMATETC *format)
{
    return format && format->cfFormat == CF_HDROP &&
           (format->dwAspect & DVASPECT_CONTENT) && (format->tymed & TYMED_HGLOBAL) &&
           (format->lindex == -1 || format->lindex == 0);
}

static HRESULT STDMETHODCALLTYPE data_get_data(IDataObject *iface, FORMATETC *format,
                                               STGMEDIUM *medium)
{
    if (!medium) return E_POINTER;
    ZeroMemory(medium, sizeof(*medium));
    if (!supports_hdrop(format)) return DV_E_FORMATETC;
    ExplorerDropData *data = (ExplorerDropData *)iface;
    SIZE_T size = GlobalSize(data->files);
    HGLOBAL copy = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!copy) return E_OUTOFMEMORY;
    void *source = GlobalLock(data->files);
    void *destination = GlobalLock(copy);
    if (!source || !destination) {
        if (source) GlobalUnlock(data->files);
        if (destination) GlobalUnlock(copy);
        GlobalFree(copy);
        return E_OUTOFMEMORY;
    }
    CopyMemory(destination, source, size);
    GlobalUnlock(copy);
    GlobalUnlock(data->files);
    medium->tymed = TYMED_HGLOBAL;
    medium->hGlobal = copy;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE data_get_data_here(IDataObject *iface, FORMATETC *format,
                                                     STGMEDIUM *medium)
{
    (void)iface; (void)format; (void)medium;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE data_query_get_data(IDataObject *iface, FORMATETC *format)
{
    (void)iface;
    return supports_hdrop(format) ? S_OK : DV_E_FORMATETC;
}

static HRESULT STDMETHODCALLTYPE data_canonical(IDataObject *iface, FORMATETC *input,
                                                FORMATETC *output)
{
    (void)iface;
    if (!input || !output) return E_POINTER;
    *output = *input;
    output->ptd = NULL;
    return DATA_S_SAMEFORMATETC;
}

static HRESULT STDMETHODCALLTYPE data_set_data(IDataObject *iface, FORMATETC *format,
                                               STGMEDIUM *medium, BOOL release)
{
    (void)iface; (void)format; (void)medium; (void)release;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE formats_query_interface(IEnumFORMATETC *iface, REFIID iid,
                                                          void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_IEnumFORMATETC))
        return E_NOINTERFACE;
    *out = iface;
    iface->lpVtbl->AddRef(iface);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE formats_add_ref(IEnumFORMATETC *iface)
{
    return (ULONG)InterlockedIncrement(&((ExplorerDropFormats *)iface)->references);
}

static ULONG STDMETHODCALLTYPE formats_release(IEnumFORMATETC *iface)
{
    ExplorerDropFormats *formats = (ExplorerDropFormats *)iface;
    LONG references = InterlockedDecrement(&formats->references);
    if (!references) HeapFree(GetProcessHeap(), 0, formats);
    return (ULONG)references;
}

static HRESULT STDMETHODCALLTYPE formats_next(IEnumFORMATETC *iface, ULONG requested,
                                              FORMATETC *formats, ULONG *fetched)
{
    ExplorerDropFormats *state = (ExplorerDropFormats *)iface;
    if (requested && !formats) return E_POINTER;
    if (requested != 1 && !fetched) return E_POINTER;
    ULONG returned = 0;
    if (requested && !state->exhausted) {
        formats[0] = (FORMATETC){
            .cfFormat = CF_HDROP,
            .dwAspect = DVASPECT_CONTENT,
            .lindex = -1,
            .tymed = TYMED_HGLOBAL,
        };
        state->exhausted = TRUE;
        returned = 1;
    }
    if (fetched) *fetched = returned;
    return returned == requested ? S_OK : S_FALSE;
}

static HRESULT STDMETHODCALLTYPE formats_skip(IEnumFORMATETC *iface, ULONG count)
{
    ExplorerDropFormats *state = (ExplorerDropFormats *)iface;
    if (!count) return S_OK;
    if (state->exhausted) return S_FALSE;
    state->exhausted = TRUE;
    return count == 1 ? S_OK : S_FALSE;
}

static HRESULT STDMETHODCALLTYPE formats_reset(IEnumFORMATETC *iface)
{
    ((ExplorerDropFormats *)iface)->exhausted = FALSE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE formats_clone(IEnumFORMATETC *iface, IEnumFORMATETC **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    ExplorerDropFormats *clone = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*clone));
    if (!clone) return E_OUTOFMEMORY;
    clone->iface.lpVtbl = iface->lpVtbl;
    clone->references = 1;
    clone->exhausted = ((ExplorerDropFormats *)iface)->exhausted;
    *out = &clone->iface;
    return S_OK;
}

static const IEnumFORMATETCVtbl formats_vtable = {
    formats_query_interface, formats_add_ref, formats_release,
    formats_next, formats_skip, formats_reset, formats_clone,
};

static HRESULT STDMETHODCALLTYPE data_enum(IDataObject *iface, DWORD direction,
                                           IEnumFORMATETC **enumerator)
{
    (void)iface;
    if (!enumerator) return E_POINTER;
    *enumerator = NULL;
    if (direction != DATADIR_GET) return E_NOTIMPL;
    ExplorerDropFormats *formats = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                              sizeof(*formats));
    if (!formats) return E_OUTOFMEMORY;
    formats->iface.lpVtbl = &formats_vtable;
    formats->references = 1;
    *enumerator = &formats->iface;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE data_advise(IDataObject *iface, FORMATETC *format, DWORD flags,
                                             IAdviseSink *sink, DWORD *connection)
{
    (void)iface; (void)format; (void)flags; (void)sink; (void)connection;
    return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE data_unadvise(IDataObject *iface, DWORD connection)
{
    (void)iface; (void)connection;
    return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE data_enum_advise(IDataObject *iface, IEnumSTATDATA **enumerator)
{
    (void)iface;
    if (enumerator) *enumerator = NULL;
    return OLE_E_ADVISENOTSUPPORTED;
}

static const IDataObjectVtbl data_vtable = {
    data_query_interface, data_add_ref, data_release, data_get_data, data_get_data_here,
    data_query_get_data, data_canonical, data_set_data, data_enum, data_advise,
    data_unadvise, data_enum_advise,
};

static HRESULT STDMETHODCALLTYPE source_query_interface(IDropSource *iface, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_IDropSource))
        return E_NOINTERFACE;
    *out = iface;
    iface->lpVtbl->AddRef(iface);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE source_add_ref(IDropSource *iface)
{
    return (ULONG)InterlockedIncrement(&((ExplorerDropSource *)iface)->references);
}

static ULONG STDMETHODCALLTYPE source_release(IDropSource *iface)
{
    ExplorerDropSource *source = (ExplorerDropSource *)iface;
    LONG references = InterlockedDecrement(&source->references);
    if (!references) HeapFree(GetProcessHeap(), 0, source);
    return (ULONG)references;
}

static HRESULT STDMETHODCALLTYPE source_continue_drag(IDropSource *iface, BOOL escape, DWORD keys)
{
    (void)iface;
    if (escape) return DRAGDROP_S_CANCEL;
    return (keys & MK_LBUTTON) ? S_OK : DRAGDROP_S_DROP;
}

static HRESULT STDMETHODCALLTYPE source_feedback(IDropSource *iface, DWORD effect)
{
    (void)iface; (void)effect;
    return DRAGDROP_S_USEDEFAULTCURSORS;
}

static const IDropSourceVtbl source_vtable = {
    source_query_interface, source_add_ref, source_release,
    source_continue_drag, source_feedback,
};

ExplorerDropTarget *ExplorerDropCreate(HWND window, ExplorerDropGetDestination get_destination,
                                       ExplorerDropCompleted completed, void *context)
{
    if (!IsWindow(window) || !get_destination) return NULL;
    ExplorerDropTarget *target = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*target));
    if (!target) return NULL;
    target->iface.lpVtbl = &drop_vtable;
    target->references = 1;
    target->window = window;
    target->get_destination = get_destination;
    target->completed = completed;
    target->context = context;
    if (FAILED(RegisterDragDrop(window, &target->iface))) {
        target->iface.lpVtbl->Release(&target->iface);
        return NULL;
    }
    return target;
}

void ExplorerDropDestroy(ExplorerDropTarget *target)
{
    if (!target) return;
    RevokeDragDrop(target->window);
    target->iface.lpVtbl->Release(&target->iface);
}

DWORD ExplorerDropBeginDrag(const WCHAR (*paths)[MAX_PATH], UINT count)
{
    if (!paths || !count || count > EXPLORER_DROP_LIMIT) return DROPEFFECT_NONE;
    SIZE_T chars = 1;
    for (UINT i = 0; i < count; ++i) {
        SIZE_T length = wcslen(paths[i]);
        if (!length || length >= MAX_PATH || chars > SIZE_MAX - length - 1)
            return DROPEFFECT_NONE;
        chars += length + 1;
    }
    if (chars > (SIZE_MAX - sizeof(DROPFILES)) / sizeof(WCHAR)) return DROPEFFECT_NONE;
    SIZE_T bytes = sizeof(DROPFILES) + chars * sizeof(WCHAR);
    HGLOBAL files = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    DROPFILES *drop = files ? GlobalLock(files) : NULL;
    if (!drop) {
        if (files) GlobalFree(files);
        return DROPEFFECT_NONE;
    }
    drop->pFiles = sizeof(*drop);
    drop->fWide = TRUE;
    WCHAR *cursor = (WCHAR *)(drop + 1);
    for (UINT i = 0; i < count; ++i) {
        SIZE_T length = wcslen(paths[i]);
        CopyMemory(cursor, paths[i], (length + 1) * sizeof(WCHAR));
        cursor += length + 1;
    }
    GlobalUnlock(files);

    ExplorerDropData *data = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*data));
    ExplorerDropSource *source = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*source));
    if (!data || !source) {
        if (data) HeapFree(GetProcessHeap(), 0, data);
        if (source) HeapFree(GetProcessHeap(), 0, source);
        GlobalFree(files);
        return DROPEFFECT_NONE;
    }
    data->iface.lpVtbl = &data_vtable;
    data->references = 1;
    data->files = files;
    source->iface.lpVtbl = &source_vtable;
    source->references = 1;

    DWORD effect = DROPEFFECT_NONE;
    DoDragDrop(&data->iface, &source->iface, DROPEFFECT_COPY | DROPEFFECT_MOVE, &effect);
    source->iface.lpVtbl->Release(&source->iface);
    data->iface.lpVtbl->Release(&data->iface);
    return effect;
}
