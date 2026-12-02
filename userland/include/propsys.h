/* propsys.h — property system interfaces shared by Shell and native apps. */
#pragma once
#include <objbase.h>
#include <oleauto.h>
#include <propkeydef.h>

DEFINE_GUID(IID_IPropertyStore, 0x886d8eeb, 0x8cf2, 0x4446, 0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99);
DEFINE_GUID(IID_IPropertyStoreCache, 0x3017056d, 0x9a91, 0x4e90, 0x93, 0x7d, 0x74, 0x6c, 0x72, 0xab, 0xbf, 0x4f);

#ifndef NOVA_PROPVARIANT_DEFINED
#define NOVA_PROPVARIANT_DEFINED
typedef struct tagPROPVARIANT {
    VARTYPE vt;
    WORD wReserved1, wReserved2, wReserved3;
    union {
        CHAR cVal; UCHAR bVal; SHORT iVal; USHORT uiVal; LONG lVal; ULONG ulVal;
        INT intVal; UINT uintVal; LARGE_INTEGER hVal; ULARGE_INTEGER uhVal;
        float fltVal; double dblVal; FILETIME filetime; CLSID *puuid;
        LPSTR pszVal; LPWSTR pwszVal; IUnknown *punkVal;
        struct { ULONG cElems; UCHAR *pElems; } caub;
        struct { ULONG cbSize; BYTE *pBlobData; } blob;
    };
} PROPVARIANT, *LPPROPVARIANT;
#ifdef __cplusplus
typedef const PROPVARIANT &REFPROPVARIANT;
#else
typedef const PROPVARIANT *REFPROPVARIANT;
#endif
#endif

typedef enum _PSC_STATE {
    PSC_NORMAL = 0,
    PSC_NOTINSOURCE = 1,
    PSC_DIRTY = 2,
    PSC_READONLY = 3
} PSC_STATE;

WINOLEAPI PropVariantClear(PROPVARIANT *propvar);
WINOLEAPI PropVariantCopy(PROPVARIANT *dest, const PROPVARIANT *src);

typedef struct IPropertyStore IPropertyStore;
#undef INTERFACE
#define INTERFACE IPropertyStore
DECLARE_INTERFACE_(IPropertyStore, IUnknown)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
#endif
    STDMETHOD(GetCount)(THIS_ DWORD *cProps) PURE;
    STDMETHOD(GetAt)(THIS_ DWORD iProp, PROPERTYKEY *pkey) PURE;
    STDMETHOD(GetValue)(THIS_ REFPROPERTYKEY key, PROPVARIANT *pv) PURE;
    STDMETHOD(SetValue)(THIS_ REFPROPERTYKEY key, REFPROPVARIANT propvar) PURE;
    STDMETHOD(Commit)(THIS) PURE;
    END_INTERFACE
};

typedef struct IPropertyStoreCache IPropertyStoreCache;
#undef INTERFACE
#define INTERFACE IPropertyStoreCache
DECLARE_INTERFACE_(IPropertyStoreCache, IPropertyStore)
{
    BEGIN_INTERFACE
#ifndef __cplusplus
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **ppv) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
    STDMETHOD(GetCount)(THIS_ DWORD *cProps) PURE;
    STDMETHOD(GetAt)(THIS_ DWORD iProp, PROPERTYKEY *pkey) PURE;
    STDMETHOD(GetValue)(THIS_ REFPROPERTYKEY key, PROPVARIANT *pv) PURE;
    STDMETHOD(SetValue)(THIS_ REFPROPERTYKEY key, REFPROPVARIANT propvar) PURE;
    STDMETHOD(Commit)(THIS) PURE;
#endif
    STDMETHOD(GetState)(THIS_ REFPROPERTYKEY key, PSC_STATE *state) PURE;
    STDMETHOD(GetValueAndState)(THIS_ REFPROPERTYKEY key, PROPVARIANT *pv, PSC_STATE *state) PURE;
    STDMETHOD(SetState)(THIS_ REFPROPERTYKEY key, PSC_STATE state) PURE;
    STDMETHOD(SetValueAndState)(THIS_ REFPROPERTYKEY key, REFPROPVARIANT propvar, PSC_STATE state) PURE;
    END_INTERFACE
};

#if defined(NOVA_BUILD_PROPSYS)
#define PROPSYSAPI __declspec(dllexport)
#else
#define PROPSYSAPI __declspec(dllimport)
#endif
PROPSYSAPI HRESULT WINAPI PSCreateMemoryPropertyStore(REFIID riid, void **ppv);
PROPSYSAPI HRESULT WINAPI PropVariantToString(const PROPVARIANT *propvar, PWSTR out, UINT cch);
PROPSYSAPI PCWSTR WINAPI PropVariantToStringWithDefault(const PROPVARIANT *propvar, LPCWSTR def);
PROPSYSAPI HRESULT WINAPI PSStringFromPropertyKey(const PROPERTYKEY *key, LPWSTR out, UINT cch);

