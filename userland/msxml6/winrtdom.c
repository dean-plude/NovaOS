/*
 * winrtdom.c — Windows.Data.Xml.Dom: the Windows Runtime's XML DOM
 * (XmlDocument and its nodes), which Windows also serves from msxml6.dll.
 * Programs reach it through RoActivateInstance("...XmlDocument") or as
 * the content of a toast or tile notification: Firefox, Thunderbird,
 * Chromium and Electron build their Windows notifications with it.
 *
 * Every Windows Runtime node here is a small object over one of this
 * DLL's own MSXML nodes (dom.c), so the tree, parsing, XPath and the
 * serializer are MSXML's.  A node object answers IXmlNode,
 * IXmlNodeSerializer and IXmlNodeSelector, and by its type IXmlElement,
 * IXmlAttribute, IXmlCharacterData and IXmlText (text and CDATA),
 * IXmlCharacterData (comments), IXmlProcessingInstruction,
 * IXmlDocumentType, or IXmlDocument and IXmlDocumentIO (the document).
 * Lists (ChildNodes, GetElementsByTagName, SelectNodes) are XmlNodeList
 * and attributes XmlNamedNodeMap; both are also IVectorView<IXmlNode>
 * and IIterable<IXmlNode>, so C++/WinRT's range-for and C#'s foreach
 * work over them.
 *
 * NodeValue, NamespaceUri, LocalName and Prefix are boxed strings
 * (Windows.Foundation.PropertyValue's), or null.  A node object made
 * elsewhere (not from this DLL) given as an argument fails with
 * E_INVALIDARG.  LoadXml fails with the parse error's code (as Windows'
 * does: 0xC00CE5xx).  XmlLoadSettings is here and is applied;
 * LoadXmlFromBuffer (IXmlDocumentIO2), SaveToFileAsync and the
 * LoadFrom*Async statics are not here yet.
 */
#include "msxml_private.h"
#include <stddef.h>
#include <roapi.h>

#define DEFINE_IID(name, a, b, c, d0, d1, d2, d3, d4, d5, d6, d7) \
    static const GUID name = { a, b, c, { d0, d1, d2, d3, d4, d5, d6, d7 } }
DEFINE_IID(IID_IInspectable_x,    0xAF86E2E0, 0xB12D, 0x4C6A, 0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90);
DEFINE_IID(IID_IAgileObject_x,    0x94EA2B94, 0xE9CC, 0x49E0, 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90);
DEFINE_IID(IID_IActivationFactory_x, 0x00000035, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
/* Windows.Data.Xml.Dom (Windows.winmd) */
DEFINE_IID(IID_IXmlNode,          0x1C741D59, 0x2122, 0x47D5, 0xA8, 0x56, 0x83, 0xF3, 0xD4, 0x21, 0x48, 0x75);
DEFINE_IID(IID_IXmlNodeSerializer, 0x5CC5B382, 0xE6DD, 0x4991, 0xAB, 0xEF, 0x06, 0xD8, 0xD2, 0xE7, 0xBD, 0x0C);
DEFINE_IID(IID_IXmlNodeSelector,  0x63DBBA8B, 0xD0DB, 0x4FE1, 0xB7, 0x45, 0xF9, 0x43, 0x3A, 0xFD, 0xC2, 0x5B);
DEFINE_IID(IID_IXmlDocument,      0xF7F3A506, 0x1E87, 0x42D6, 0xBC, 0xFB, 0xB8, 0xC8, 0x09, 0xFA, 0x54, 0x94);
DEFINE_IID(IID_IXmlDocumentIO,    0x6CD0E74E, 0xEE65, 0x4489, 0x9E, 0xBF, 0xCA, 0x43, 0xE8, 0x7B, 0xA6, 0x37);
DEFINE_IID(IID_IXmlElement,       0x2DFB8A1F, 0x6B10, 0x4EF8, 0x9F, 0x83, 0xEF, 0xCC, 0xE8, 0xFA, 0xEC, 0x37);
DEFINE_IID(IID_IXmlAttribute,     0xAC144AA4, 0xB4F1, 0x4DB6, 0xB2, 0x06, 0x8A, 0x22, 0xC3, 0x08, 0xDB, 0x0A);
DEFINE_IID(IID_IXmlCharacterData, 0x132E42AB, 0x4E36, 0x4DF6, 0xB1, 0xC8, 0x0C, 0xE6, 0x2F, 0xD8, 0x8B, 0x26);
DEFINE_IID(IID_IXmlText,          0xF931A4CB, 0x308D, 0x4760, 0xA1, 0xD5, 0x43, 0xB6, 0x74, 0x50, 0xAC, 0x7E);
DEFINE_IID(IID_IXmlCDataSection,  0x4D04B46F, 0xC8BD, 0x45B4, 0x88, 0x99, 0x04, 0x00, 0xD7, 0xC2, 0xC6, 0x0F);
DEFINE_IID(IID_IXmlComment,       0xBCA474D5, 0xB61F, 0x4611, 0x9C, 0xAC, 0x2E, 0x92, 0xE3, 0x47, 0x6D, 0x47);
DEFINE_IID(IID_IXmlDocumentFragment, 0xE2EA6A96, 0x0C21, 0x44A5, 0x8B, 0xC9, 0x9E, 0x4A, 0x26, 0x27, 0x08, 0xEC);
DEFINE_IID(IID_IXmlEntityReference, 0x2E2F47BC, 0xC3D0, 0x4CCF, 0xBB, 0x86, 0x0A, 0xB8, 0xC3, 0x6A, 0x61, 0xCF);
DEFINE_IID(IID_IXmlProcessingInstruction, 0x2707FD1E, 0x1E92, 0x4ECE, 0xB6, 0xF4, 0x26, 0xF0, 0x69, 0x07, 0x8D, 0xDC);
DEFINE_IID(IID_IXmlDocumentType,  0xF7342425, 0x9781, 0x4964, 0x8E, 0x94, 0x9B, 0x1C, 0x6D, 0xFC, 0x9B, 0xC7);
DEFINE_IID(IID_IXmlDomImplementation, 0x6DE58132, 0xF11D, 0x4FBB, 0x8C, 0xC6, 0x58, 0x3C, 0xBA, 0x93, 0x11, 0x2F);
DEFINE_IID(IID_IXmlNodeList,      0x8C60AD77, 0x83A4, 0x4EC1, 0x9C, 0x54, 0x7B, 0xA4, 0x29, 0xE1, 0x3D, 0xA6);
DEFINE_IID(IID_IXmlNamedNodeMap,  0xB3A69EB0, 0xAAB0, 0x4B82, 0xA6, 0xFA, 0xB1, 0x45, 0x3F, 0x7C, 0x02, 0x1B);
DEFINE_IID(IID_IXmlLoadSettings,  0x58AA07A8, 0xFED6, 0x46F7, 0xB4, 0xC5, 0xFB, 0x1B, 0xA7, 0x21, 0x08, 0xD6);
/* the generic instances over IXmlNode (pinterface IIDs, tools/winrt/abigen.py's) */
DEFINE_IID(IID_IVectorView_XmlNode, 0x139D959E, 0xE7B5, 0x5CB6, 0xA5, 0x96, 0x4B, 0x54, 0x44, 0x78, 0xDA, 0x9B);
DEFINE_IID(IID_IIterable_XmlNode, 0xF1146FFC, 0x8C92, 0x56E8, 0x93, 0xF1, 0x71, 0x1F, 0x86, 0x72, 0x26, 0x33);
DEFINE_IID(IID_IIterator_XmlNode, 0x3833A35E, 0x2C61, 0x56BD, 0xB0, 0x93, 0x36, 0x94, 0x16, 0x5F, 0x88, 0x98);
/* Windows.Foundation's boxing */
DEFINE_IID(IID_IPropertyValueStatics, 0x629BDBC8, 0xD932, 0x4FF4, 0x96, 0xB9, 0x8D, 0x96, 0xC5, 0xC1, 0xE8, 0x58);
DEFINE_IID(IID_IPropertyValue,    0x4BD682DD, 0x7554, 0x40E9, 0x9A, 0x9B, 0x82, 0x65, 0x4E, 0xDE, 0x7E, 0x62);
/* (private) the node object itself, from any of its interfaces */
DEFINE_IID(IID_WinrtNodeSelf,     0x6E6F7661, 0x786D, 0x4C64, 0x6F, 0x6D, 0x2D, 0x6E, 0x6F, 0x64, 0x65, 0x21);

#define E_BOUNDS_ ((HRESULT)0x8000000BL)
typedef unsigned char Bool8;                     /* the Windows Runtime's Boolean (one byte) */
typedef HRESULT (STDMETHODCALLTYPE *QiFn)(void *, REFIID, void **);
typedef ULONG (STDMETHODCALLTYPE *RefFn)(void *);
#define SLOT(o, i) ((*(void *const *const *)(o))[i])
static void obj_release(void *o) { if (o) ((RefFn)SLOT(o, 2))(o); }
static void com_release(void *o) { if (o) ((IUnknown *)o)->lpVtbl->Release((IUnknown *)o); }

static HRESULT STDMETHODCALLTYPE no_iids(void *o, ULONG *n, GUID **iids) { (void)o; if (!n || !iids) return E_POINTER; *n = 0; *iids = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE base_trust(void *o, int *t) { (void)o; if (!t) return E_POINTER; *t = 0; return S_OK; }
static BOOL is_base(REFIID iid)
{
    return IsEqualGUID(iid, &IID_IUnknown) || IsEqualGUID(iid, &IID_IInspectable_x) || IsEqualGUID(iid, &IID_IAgileObject_x);
}
static HRESULT named(const WCHAR *s, HSTRING *out)
{
    if (!out) return E_POINTER;
    return WindowsCreateString(s, (UINT32)wcslen(s), out);
}

/* ---- strings ---- */
static BSTR hs_bstr(HSTRING h)                   /* NULL only when out of memory */
{
    UINT32 n = 0;
    const WCHAR *p = WindowsGetStringRawBuffer(h, &n);
    return SysAllocStringLen(p ? p : L"", n);
}

/* a BSTR result to an HSTRING one: takes b */
static HRESULT give_str(HRESULT hr, BSTR b, HSTRING *out)
{
    if (!out) { SysFreeString(b); return E_POINTER; }
    *out = 0;
    if (FAILED(hr)) { SysFreeString(b); return hr; }
    hr = WindowsCreateString(b, b ? SysStringLen(b) : 0, out);
    SysFreeString(b);
    return hr;
}

/* boxed strings (Windows.Foundation.PropertyValue's IPropertyValue) */
static void *g_pv_statics;
static void *pv_statics(void)
{
    if (!g_pv_statics) {
        HSTRING_HEADER hh;
        HSTRING cls;
        static const WCHAR name[] = L"Windows.Foundation.PropertyValue";
        void *st = 0;
        if (SUCCEEDED(WindowsCreateStringReference(name, (UINT32)(sizeof name / sizeof name[0] - 1), &hh, &cls)) &&
            SUCCEEDED(RoGetActivationFactory(cls, &IID_IPropertyValueStatics, &st)) &&
            InterlockedCompareExchangePointer(&g_pv_statics, st, 0))
            obj_release(st);                     /* (another thread got there first) */
    }
    return g_pv_statics;
}

/* a string as a boxed string; NULL or empty: null when empty_null */
static HRESULT box_bstr(const WCHAR *s, UINT32 n, BOOL empty_null, void **out)
{
    if (!out) return E_POINTER;
    *out = 0;
    if (!s || (!n && empty_null)) return S_OK;
    void *st = pv_statics();
    if (!st) return E_FAIL;
    HSTRING h;
    HRESULT hr = WindowsCreateString(s, n, &h);
    if (FAILED(hr)) return hr;
    hr = ((HRESULT (STDMETHODCALLTYPE *)(void *, HSTRING, void **))SLOT(st, 18))(st, h, out);   /* CreateString */
    WindowsDeleteString(h);
    return hr;
}

static HRESULT give_boxed(HRESULT hr, BSTR b, void **out)
{
    if (SUCCEEDED(hr)) hr = box_bstr(b, b ? SysStringLen(b) : 0, TRUE, out);
    else if (out) *out = 0;
    SysFreeString(b);
    return hr;
}

/* a boxed string (or null: *out NULL) as a BSTR */
static HRESULT unbox_bstr(void *obj, BSTR *out)
{
    *out = 0;
    if (!obj) return S_OK;
    void *pv = 0;
    if (FAILED(((QiFn)SLOT(obj, 0))(obj, &IID_IPropertyValue, &pv))) return E_INVALIDARG;
    HSTRING h = 0;
    HRESULT hr = ((HRESULT (STDMETHODCALLTYPE *)(void *, HSTRING *))SLOT(pv, 19))(pv, &h);   /* GetString */
    obj_release(pv);
    if (FAILED(hr)) return hr;
    *out = hs_bstr(h);
    WindowsDeleteString(h);
    return *out ? S_OK : E_OUTOFMEMORY;
}

/* ---- the node objects ---- */
typedef struct WNode {
    const void *const *vt_node;          /* IXmlNode (and the interfaces with no methods of their own) */
    const void *const *vt_ser;           /* IXmlNodeSerializer */
    const void *const *vt_sel;           /* IXmlNodeSelector */
    const void *const *vt_a;             /* by type: IXmlElement, IXmlAttribute, IXmlCharacterData,
                                          * IXmlProcessingInstruction, IXmlDocumentType, IXmlDocument */
    const void *const *vt_b;             /* IXmlText (text, CDATA), IXmlDocumentIO (the document) */
    LONG refs;
    IXMLDOMNode *n;
    DOMNodeType type;
} WNode;
#define FROM(p, f) ((WNode *)((char *)(p) - offsetof(WNode, f)))

static const void *const node_vt[], *const ser_vt[], *const sel_vt[], *const element_vt[], *const attr_vt[],
    *const chardata_vt[], *const text_vt[], *const pi_vt[], *const doctype_vt[], *const document_vt[], *const docio_vt[];

static HRESULT STDMETHODCALLTYPE wn_qi(WNode *w, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = 0;
    void *p = 0;
    DOMNodeType t = w->type;
    if (is_base(iid) || IsEqualGUID(iid, &IID_IXmlNode)) p = &w->vt_node;
    else if (IsEqualGUID(iid, &IID_IXmlNodeSerializer)) p = &w->vt_ser;
    else if (IsEqualGUID(iid, &IID_IXmlNodeSelector)) p = &w->vt_sel;
    else if (IsEqualGUID(iid, &IID_WinrtNodeSelf)) p = w;
    else if (IsEqualGUID(iid, &IID_IXmlElement)) p = t == NODE_ELEMENT ? &w->vt_a : 0;
    else if (IsEqualGUID(iid, &IID_IXmlAttribute)) p = t == NODE_ATTRIBUTE ? &w->vt_a : 0;
    else if (IsEqualGUID(iid, &IID_IXmlCharacterData))
        p = t == NODE_TEXT || t == NODE_CDATA_SECTION || t == NODE_COMMENT ? &w->vt_a : 0;
    else if (IsEqualGUID(iid, &IID_IXmlText)) p = t == NODE_TEXT || t == NODE_CDATA_SECTION ? &w->vt_b : 0;
    else if (IsEqualGUID(iid, &IID_IXmlCDataSection)) p = t == NODE_CDATA_SECTION ? &w->vt_node : 0;
    else if (IsEqualGUID(iid, &IID_IXmlComment)) p = t == NODE_COMMENT ? &w->vt_node : 0;
    else if (IsEqualGUID(iid, &IID_IXmlDocumentFragment)) p = t == NODE_DOCUMENT_FRAGMENT ? &w->vt_node : 0;
    else if (IsEqualGUID(iid, &IID_IXmlEntityReference)) p = t == NODE_ENTITY_REFERENCE ? &w->vt_node : 0;
    else if (IsEqualGUID(iid, &IID_IXmlProcessingInstruction)) p = t == NODE_PROCESSING_INSTRUCTION ? &w->vt_a : 0;
    else if (IsEqualGUID(iid, &IID_IXmlDocumentType)) p = t == NODE_DOCUMENT_TYPE ? &w->vt_a : 0;
    else if (IsEqualGUID(iid, &IID_IXmlDocument)) p = t == NODE_DOCUMENT ? &w->vt_a : 0;
    else if (IsEqualGUID(iid, &IID_IXmlDocumentIO)) p = t == NODE_DOCUMENT ? &w->vt_b : 0;
    if (!p) return E_NOINTERFACE;
    InterlockedIncrement(&w->refs);
    *out = p;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE wn_addref(WNode *w) { return (ULONG)InterlockedIncrement(&w->refs); }
static ULONG STDMETHODCALLTYPE wn_release(WNode *w)
{
    LONG r = InterlockedDecrement(&w->refs);
    if (!r) {
        com_release(w->n);
        mem_free(w);
        InterlockedDecrement(&g_objects);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE wn_name(WNode *w, HSTRING *out)
{
    static const WCHAR *const names[] = {
        L"Windows.Data.Xml.Dom.XmlElement", L"Windows.Data.Xml.Dom.XmlElement", L"Windows.Data.Xml.Dom.XmlAttribute",
        L"Windows.Data.Xml.Dom.XmlText", L"Windows.Data.Xml.Dom.XmlCDataSection",
        L"Windows.Data.Xml.Dom.XmlEntityReference", L"Windows.Data.Xml.Dom.DtdEntity",
        L"Windows.Data.Xml.Dom.XmlProcessingInstruction", L"Windows.Data.Xml.Dom.XmlComment",
        L"Windows.Data.Xml.Dom.XmlDocument", L"Windows.Data.Xml.Dom.XmlDocumentType",
        L"Windows.Data.Xml.Dom.XmlDocumentFragment", L"Windows.Data.Xml.Dom.DtdNotation" };
    unsigned t = (unsigned)w->type;
    return named(names[t < sizeof names / sizeof names[0] ? t : 0], out);
}

/* the IInspectable part of each of a node's interfaces */
#define NODE_THUNKS(f) \
    static HRESULT STDMETHODCALLTYPE f##_qi(void *p, REFIID i, void **o) { return wn_qi(FROM(p, f), i, o); } \
    static ULONG STDMETHODCALLTYPE f##_addref(void *p) { return wn_addref(FROM(p, f)); } \
    static ULONG STDMETHODCALLTYPE f##_release(void *p) { return wn_release(FROM(p, f)); } \
    static HRESULT STDMETHODCALLTYPE f##_name(void *p, HSTRING *n) { return wn_name(FROM(p, f), n); }
#define HEAD(f) (void *)f##_qi, (void *)f##_addref, (void *)f##_release, (void *)no_iids, (void *)f##_name, (void *)base_trust
NODE_THUNKS(vt_node)
NODE_THUNKS(vt_ser)
NODE_THUNKS(vt_sel)
NODE_THUNKS(vt_a)
NODE_THUNKS(vt_b)

/* an MSXML node as a Windows Runtime one, as the interface iid; takes n (NULL: *out NULL, S_OK) */
static HRESULT give_node(HRESULT hr, void *n, REFIID iid, void **out)
{
    if (!out) { com_release(n); return E_POINTER; }
    *out = 0;
    if (FAILED(hr) || !n) { com_release(n); return FAILED(hr) ? hr : S_OK; }
    IXMLDOMNode *x = 0;
    hr = ((IUnknown *)n)->lpVtbl->QueryInterface((IUnknown *)n, &IID_IXMLDOMNode, (void **)&x);
    com_release(n);
    if (FAILED(hr)) return hr;
    WNode *w = mem_alloc(sizeof *w);
    if (!w) { com_release(x); return E_OUTOFMEMORY; }
    memset(w, 0, sizeof *w);
    w->n = x;
    x->lpVtbl->get_nodeType(x, &w->type);
    w->vt_node = node_vt;
    w->vt_ser = ser_vt;
    w->vt_sel = sel_vt;
    switch (w->type) {
    case NODE_ELEMENT: w->vt_a = element_vt; break;
    case NODE_ATTRIBUTE: w->vt_a = attr_vt; break;
    case NODE_TEXT: case NODE_CDATA_SECTION: w->vt_a = chardata_vt; w->vt_b = text_vt; break;
    case NODE_COMMENT: w->vt_a = chardata_vt; break;
    case NODE_PROCESSING_INSTRUCTION: w->vt_a = pi_vt; break;
    case NODE_DOCUMENT_TYPE: w->vt_a = doctype_vt; break;
    case NODE_DOCUMENT: w->vt_a = document_vt; w->vt_b = docio_vt; break;
    default: break;
    }
    w->refs = 1;
    InterlockedIncrement(&g_objects);
    hr = wn_qi(w, iid, out);
    wn_release(w);
    return hr;
}

/* one of our node objects given as an argument: its MSXML node, with a reference (NULL: none) */
static IXMLDOMNode *arg_node(void *obj)
{
    WNode *w = 0;
    if (!obj || FAILED(((QiFn)SLOT(obj, 0))(obj, &IID_WinrtNodeSelf, (void **)&w))) return 0;
    IXMLDOMNode *n = w->n;
    n->lpVtbl->AddRef(n);
    wn_release(w);
    return n;
}

/* the MSXML node's other interface (the caller releases it) */
static void *as(WNode *w, REFIID iid)
{
    void *p = 0;
    w->n->lpVtbl->QueryInterface(w->n, iid, &p);
    return p;
}

/* the document a node belongs to (itself, for the document) */
static IXMLDOMDocument3 *owner_doc(WNode *w)
{
    IXMLDOMDocument3 *d = as(w, &IID_IXMLDOMDocument3);
    if (d) return d;
    IXMLDOMDocument *o = 0;
    if (FAILED(w->n->lpVtbl->get_ownerDocument(w->n, &o)) || !o) return 0;
    o->lpVtbl->QueryInterface(o, &IID_IXMLDOMDocument3, (void **)&d);
    o->lpVtbl->Release(o);
    return d;
}

static HRESULT list_wrap(HRESULT hr, void *l, BOOL map, void **out);

/* ---- IXmlNode ---- */
#define N(p) WNode *w = FROM(p, vt_node); IXMLDOMNode *n = w->n
static HRESULT STDMETHODCALLTYPE nd_get_value(void *p, void **out)
{
    N(p);
    VARIANT v;
    VariantInit(&v);
    HRESULT hr = n->lpVtbl->get_nodeValue(n, &v);
    if (!out) { VariantClear(&v); return E_POINTER; }
    *out = 0;
    if (SUCCEEDED(hr) && v.vt == VT_BSTR) hr = box_bstr(v.bstrVal, SysStringLen(v.bstrVal), FALSE, out);
    VariantClear(&v);
    return FAILED(hr) ? hr : S_OK;
}
static HRESULT STDMETHODCALLTYPE nd_put_value(void *p, void *value)
{
    N(p);
    VARIANT v;
    VariantInit(&v);
    HRESULT hr = unbox_bstr(value, &v.bstrVal);
    if (FAILED(hr)) return hr;
    v.vt = v.bstrVal ? VT_BSTR : VT_NULL;
    hr = n->lpVtbl->put_nodeValue(n, v);
    VariantClear(&v);
    return hr;
}
static HRESULT STDMETHODCALLTYPE nd_get_type(void *p, int *out) { N(p); (void)n; if (!out) return E_POINTER; *out = w->type; return S_OK; }
static HRESULT STDMETHODCALLTYPE nd_get_name(void *p, HSTRING *out) { N(p); BSTR b = 0; HRESULT hr = n->lpVtbl->get_nodeName(n, &b); return give_str(hr, b, out); }
static HRESULT STDMETHODCALLTYPE nd_get_parent(void *p, void **out)
{
    N(p);
    IXMLDOMNode *x = 0;
    HRESULT hr = n->lpVtbl->get_parentNode(n, &x);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE nd_get_children(void *p, void **out)
{
    N(p);
    IXMLDOMNodeList *l = 0;
    HRESULT hr = n->lpVtbl->get_childNodes(n, &l);
    return list_wrap(hr, l, FALSE, out);
}
#define NODE_GETTER(fn, m) \
    static HRESULT STDMETHODCALLTYPE fn(void *p, void **out) \
    { N(p); IXMLDOMNode *x = 0; HRESULT hr = n->lpVtbl->m(n, &x); return give_node(hr, x, &IID_IXmlNode, out); }
NODE_GETTER(nd_get_first, get_firstChild)
NODE_GETTER(nd_get_last, get_lastChild)
NODE_GETTER(nd_get_prev, get_previousSibling)
NODE_GETTER(nd_get_next, get_nextSibling)
static HRESULT STDMETHODCALLTYPE nd_get_attributes(void *p, void **out)
{
    N(p);
    IXMLDOMNamedNodeMap *m = 0;
    HRESULT hr = n->lpVtbl->get_attributes(n, &m);
    return list_wrap(hr, m, TRUE, out);
}
static HRESULT STDMETHODCALLTYPE nd_has_children(void *p, Bool8 *out)
{
    N(p);
    VARIANT_BOOL b = VARIANT_FALSE;
    HRESULT hr = n->lpVtbl->hasChildNodes(n, &b);
    if (!out) return E_POINTER;
    *out = b ? 1 : 0;
    return FAILED(hr) ? hr : S_OK;
}
static HRESULT STDMETHODCALLTYPE nd_get_owner(void *p, void **out)
{
    N(p);
    IXMLDOMDocument *d = 0;
    HRESULT hr = n->lpVtbl->get_ownerDocument(n, &d);
    return give_node(hr, d, &IID_IXmlDocument, out);
}
static HRESULT STDMETHODCALLTYPE nd_insert_before(void *p, void *child, void *ref, void **out)
{
    N(p);
    IXMLDOMNode *c = arg_node(child), *r = arg_node(ref), *x = 0;
    if (!c || (ref && !r)) { com_release(c); com_release(r); return E_INVALIDARG; }
    VARIANT v;
    VariantInit(&v);
    if (r) { v.vt = VT_DISPATCH; v.pdispVal = (IDispatch *)r; }
    else v.vt = VT_NULL;
    HRESULT hr = n->lpVtbl->insertBefore(n, c, v, &x);
    com_release(c);
    com_release(r);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE nd_replace_child(void *p, void *child, void *old, void **out)
{
    N(p);
    IXMLDOMNode *c = arg_node(child), *o = arg_node(old), *x = 0;
    HRESULT hr = c && o ? n->lpVtbl->replaceChild(n, c, o, &x) : E_INVALIDARG;
    com_release(c);
    com_release(o);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE nd_remove_child(void *p, void *child, void **out)
{
    N(p);
    IXMLDOMNode *c = arg_node(child), *x = 0;
    HRESULT hr = c ? n->lpVtbl->removeChild(n, c, &x) : E_INVALIDARG;
    com_release(c);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE nd_append_child(void *p, void *child, void **out)
{
    N(p);
    IXMLDOMNode *c = arg_node(child), *x = 0;
    HRESULT hr = c ? n->lpVtbl->appendChild(n, c, &x) : E_INVALIDARG;
    com_release(c);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE nd_clone(void *p, Bool8 deep, void **out)
{
    N(p);
    IXMLDOMNode *x = 0;
    HRESULT hr = n->lpVtbl->cloneNode(n, deep ? VARIANT_TRUE : VARIANT_FALSE, &x);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE nd_get_ns(void *p, void **out) { N(p); BSTR b = 0; HRESULT hr = n->lpVtbl->get_namespaceURI(n, &b); return give_boxed(hr, b, out); }
static HRESULT STDMETHODCALLTYPE nd_get_local(void *p, void **out)
{
    N(p);
    BSTR b = 0;
    HRESULT hr = w->type == NODE_ELEMENT || w->type == NODE_ATTRIBUTE ? n->lpVtbl->get_baseName(n, &b) : S_OK;
    return give_boxed(hr, b, out);
}
static HRESULT STDMETHODCALLTYPE nd_get_prefix(void *p, void **out) { N(p); BSTR b = 0; HRESULT hr = n->lpVtbl->get_prefix(n, &b); return give_boxed(hr, b, out); }
static HRESULT STDMETHODCALLTYPE nd_normalize(void *p)
{
    N(p);
    (void)n;
    IXMLDOMElement *e = as(w, &IID_IXMLDOMElement);
    if (!e) return S_OK;
    HRESULT hr = e->lpVtbl->normalize(e);
    e->lpVtbl->Release(e);
    return hr;
}
static HRESULT STDMETHODCALLTYPE nd_put_prefix(void *p, void *v) { (void)p; (void)v; return E_NOTIMPL; }

static const void *const node_vt[] = {
    HEAD(vt_node), (void *)nd_get_value, (void *)nd_put_value, (void *)nd_get_type, (void *)nd_get_name,
    (void *)nd_get_parent, (void *)nd_get_children, (void *)nd_get_first, (void *)nd_get_last, (void *)nd_get_prev,
    (void *)nd_get_next, (void *)nd_get_attributes, (void *)nd_has_children, (void *)nd_get_owner,
    (void *)nd_insert_before, (void *)nd_replace_child, (void *)nd_remove_child, (void *)nd_append_child,
    (void *)nd_clone, (void *)nd_get_ns, (void *)nd_get_local, (void *)nd_get_prefix, (void *)nd_normalize,
    (void *)nd_put_prefix };

/* ---- IXmlNodeSerializer ---- */
static HRESULT STDMETHODCALLTYPE ser_get_xml(void *p, HSTRING *out) { WNode *w = FROM(p, vt_ser); BSTR b = 0; HRESULT hr = w->n->lpVtbl->get_xml(w->n, &b); return give_str(hr, b, out); }
static HRESULT STDMETHODCALLTYPE ser_get_text(void *p, HSTRING *out) { WNode *w = FROM(p, vt_ser); BSTR b = 0; HRESULT hr = w->n->lpVtbl->get_text(w->n, &b); return give_str(hr, b, out); }
static HRESULT STDMETHODCALLTYPE ser_put_text(void *p, HSTRING v)
{
    WNode *w = FROM(p, vt_ser);
    BSTR b = hs_bstr(v);
    if (!b) return E_OUTOFMEMORY;
    HRESULT hr = w->n->lpVtbl->put_text(w->n, b);
    SysFreeString(b);
    return hr;
}
static const void *const ser_vt[] = { HEAD(vt_ser), (void *)ser_get_xml, (void *)ser_get_text, (void *)ser_put_text };

/* ---- IXmlNodeSelector ---- */
static HRESULT select(WNode *w, HSTRING xpath, void *ns, BOOL one, void **out)
{
    if (!out) return E_POINTER;
    *out = 0;
    BSTR q = hs_bstr(xpath);
    if (!q) return E_OUTOFMEMORY;
    HRESULT hr = S_OK;
    if (ns) {                                    /* "xmlns:a='uri' ...", as the document's SelectionNamespaces */
        VARIANT v;
        VariantInit(&v);
        hr = unbox_bstr(ns, &v.bstrVal);
        IXMLDOMDocument3 *d = SUCCEEDED(hr) ? owner_doc(w) : 0;
        if (d) {
            v.vt = VT_BSTR;
            BSTR prop = SysAllocString(L"SelectionNamespaces");
            hr = d->lpVtbl->setProperty(d, prop, v);
            SysFreeString(prop);
            d->lpVtbl->Release(d);
        }
        VariantClear(&v);
    }
    if (SUCCEEDED(hr)) {
        if (one) {
            IXMLDOMNode *x = 0;
            hr = w->n->lpVtbl->selectSingleNode(w->n, q, &x);
            hr = give_node(hr, x, &IID_IXmlNode, out);
        } else {
            IXMLDOMNodeList *l = 0;
            hr = w->n->lpVtbl->selectNodes(w->n, q, &l);
            hr = list_wrap(hr, l, FALSE, out);
        }
    }
    SysFreeString(q);
    return hr;
}
static HRESULT STDMETHODCALLTYPE sel_one(void *p, HSTRING x, void **out) { return select(FROM(p, vt_sel), x, 0, TRUE, out); }
static HRESULT STDMETHODCALLTYPE sel_all(void *p, HSTRING x, void **out) { return select(FROM(p, vt_sel), x, 0, FALSE, out); }
static HRESULT STDMETHODCALLTYPE sel_one_ns(void *p, HSTRING x, void *ns, void **out) { return select(FROM(p, vt_sel), x, ns, TRUE, out); }
static HRESULT STDMETHODCALLTYPE sel_all_ns(void *p, HSTRING x, void *ns, void **out) { return select(FROM(p, vt_sel), x, ns, FALSE, out); }
static const void *const sel_vt[] = { HEAD(vt_sel), (void *)sel_one, (void *)sel_all, (void *)sel_one_ns, (void *)sel_all_ns };

/* ---- IXmlElement ---- */
#define E(p) WNode *w = FROM(p, vt_a); IXMLDOMElement *e = (IXMLDOMElement *)w->n   /* (an element's IXMLDOMNode is its IXMLDOMElement) */
static HRESULT STDMETHODCALLTYPE el_tag(void *p, HSTRING *out) { E(p); (void)w; BSTR b = 0; HRESULT hr = e->lpVtbl->get_tagName(e, &b); return give_str(hr, b, out); }
static HRESULT STDMETHODCALLTYPE el_get_attr(void *p, HSTRING name, HSTRING *out)
{
    E(p);
    (void)w;
    BSTR b = hs_bstr(name);
    if (!b) return E_OUTOFMEMORY;
    VARIANT v;
    VariantInit(&v);
    HRESULT hr = e->lpVtbl->getAttribute(e, b, &v);
    SysFreeString(b);
    BSTR s = 0;
    if (SUCCEEDED(hr) && v.vt == VT_BSTR) { s = v.bstrVal; v.vt = VT_EMPTY; }  /* (none: the empty string) */
    VariantClear(&v);
    return give_str(hr, s, out);
}
static HRESULT STDMETHODCALLTYPE el_set_attr(void *p, HSTRING name, HSTRING value)
{
    E(p);
    (void)w;
    BSTR b = hs_bstr(name);
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BSTR;
    v.bstrVal = hs_bstr(value);
    HRESULT hr = b && v.bstrVal ? e->lpVtbl->setAttribute(e, b, v) : E_OUTOFMEMORY;
    SysFreeString(b);
    VariantClear(&v);
    return hr;
}
static HRESULT STDMETHODCALLTYPE el_remove_attr(void *p, HSTRING name)
{
    E(p);
    (void)w;
    BSTR b = hs_bstr(name);
    HRESULT hr = b ? e->lpVtbl->removeAttribute(e, b) : E_OUTOFMEMORY;
    SysFreeString(b);
    return FAILED(hr) ? hr : S_OK;
}
static HRESULT STDMETHODCALLTYPE el_get_attr_node(void *p, HSTRING name, void **out)
{
    E(p);
    (void)w;
    BSTR b = hs_bstr(name);
    IXMLDOMAttribute *a = 0;
    HRESULT hr = b ? e->lpVtbl->getAttributeNode(e, b, &a) : E_OUTOFMEMORY;
    SysFreeString(b);
    return give_node(hr, a, &IID_IXmlAttribute, out);
}
static HRESULT STDMETHODCALLTYPE el_set_attr_node(void *p, void *attr, void **out)
{
    E(p);
    (void)w;
    IXMLDOMNode *n = arg_node(attr);
    IXMLDOMAttribute *a = 0, *old = 0;
    if (n) n->lpVtbl->QueryInterface(n, &IID_IXMLDOMAttribute, (void **)&a);
    com_release(n);
    HRESULT hr = a ? e->lpVtbl->setAttributeNode(e, a, &old) : E_INVALIDARG;
    com_release(a);
    return give_node(hr, old, &IID_IXmlAttribute, out);
}
static HRESULT STDMETHODCALLTYPE el_remove_attr_node(void *p, void *attr, void **out)
{
    E(p);
    (void)w;
    IXMLDOMNode *n = arg_node(attr);
    IXMLDOMAttribute *a = 0, *old = 0;
    if (n) n->lpVtbl->QueryInterface(n, &IID_IXMLDOMAttribute, (void **)&a);
    com_release(n);
    HRESULT hr = a ? e->lpVtbl->removeAttributeNode(e, a, &old) : E_INVALIDARG;
    com_release(a);
    return give_node(hr, old, &IID_IXmlAttribute, out);
}
static HRESULT STDMETHODCALLTYPE el_by_tag(void *p, HSTRING name, void **out)
{
    E(p);
    (void)w;
    BSTR b = hs_bstr(name);
    IXMLDOMNodeList *l = 0;
    HRESULT hr = b ? e->lpVtbl->getElementsByTagName(e, b, &l) : E_OUTOFMEMORY;
    SysFreeString(b);
    return list_wrap(hr, l, FALSE, out);
}
/* the attribute namespaceUri/localName, from the element's attributes */
static HRESULT ns_attr_node(IXMLDOMElement *e, void *ns, HSTRING local, BOOL remove, IXMLDOMNode **out)
{
    *out = 0;
    BSTR uri = 0, name = 0;
    HRESULT hr = unbox_bstr(ns, &uri);
    if (FAILED(hr)) return hr;
    if (!uri) uri = SysAllocString(L"");
    name = hs_bstr(local);
    IXMLDOMNamedNodeMap *m = 0;
    if (uri && name) hr = e->lpVtbl->get_attributes(e, &m);
    else hr = E_OUTOFMEMORY;
    if (SUCCEEDED(hr) && m) {
        hr = remove ? m->lpVtbl->removeQualifiedItem(m, name, uri, out) : m->lpVtbl->getQualifiedItem(m, name, uri, out);
        m->lpVtbl->Release(m);
    }
    SysFreeString(uri);
    SysFreeString(name);
    return hr;
}
static HRESULT STDMETHODCALLTYPE el_set_attr_ns(void *p, void *ns, HSTRING qname, HSTRING value)
{
    E(p);
    BSTR uri = 0;
    HRESULT hr = unbox_bstr(ns, &uri);
    if (FAILED(hr)) return hr;
    if (!uri || !SysStringLen(uri)) { SysFreeString(uri); return el_set_attr(p, qname, value); }
    IXMLDOMDocument3 *d = owner_doc(w);
    BSTR name = hs_bstr(qname);
    VARIANT type, v;
    VariantInit(&type);
    VariantInit(&v);
    type.vt = VT_I4;
    type.lVal = NODE_ATTRIBUTE;
    v.vt = VT_BSTR;
    v.bstrVal = hs_bstr(value);
    IXMLDOMNode *a = 0;
    IXMLDOMAttribute *at = 0, *old = 0;
    hr = d && name && v.bstrVal ? d->lpVtbl->createNode(d, type, name, uri, &a) : E_OUTOFMEMORY;
    if (SUCCEEDED(hr)) hr = a->lpVtbl->put_nodeValue(a, v);
    if (SUCCEEDED(hr)) hr = a->lpVtbl->QueryInterface(a, &IID_IXMLDOMAttribute, (void **)&at);
    if (SUCCEEDED(hr)) hr = e->lpVtbl->setAttributeNode(e, at, &old);
    com_release(old);
    com_release(at);
    com_release(a);
    if (d) d->lpVtbl->Release(d);
    SysFreeString(name);
    SysFreeString(uri);
    VariantClear(&v);
    return FAILED(hr) ? hr : S_OK;
}
static HRESULT STDMETHODCALLTYPE el_get_attr_ns(void *p, void *ns, HSTRING local, HSTRING *out)
{
    E(p);
    (void)w;
    IXMLDOMNode *a = 0;
    HRESULT hr = ns_attr_node(e, ns, local, FALSE, &a);
    BSTR s = 0;
    if (SUCCEEDED(hr) && a) hr = a->lpVtbl->get_text(a, &s);
    com_release(a);
    return give_str(hr, s, out);
}
static HRESULT STDMETHODCALLTYPE el_remove_attr_ns(void *p, void *ns, HSTRING local)
{
    E(p);
    (void)w;
    IXMLDOMNode *a = 0;
    HRESULT hr = ns_attr_node(e, ns, local, TRUE, &a);
    com_release(a);
    return FAILED(hr) ? hr : S_OK;
}
static HRESULT STDMETHODCALLTYPE el_get_attr_node_ns(void *p, void *ns, HSTRING local, void **out)
{
    E(p);
    (void)w;
    IXMLDOMNode *a = 0;
    HRESULT hr = ns_attr_node(e, ns, local, FALSE, &a);
    return give_node(hr, a, &IID_IXmlAttribute, out);
}
static const void *const element_vt[] = {
    HEAD(vt_a), (void *)el_tag, (void *)el_get_attr, (void *)el_set_attr, (void *)el_remove_attr,
    (void *)el_get_attr_node, (void *)el_set_attr_node, (void *)el_remove_attr_node, (void *)el_by_tag,
    (void *)el_set_attr_ns, (void *)el_get_attr_ns, (void *)el_remove_attr_ns, (void *)el_set_attr_node,
    (void *)el_get_attr_node_ns };

/* ---- IXmlAttribute ---- */
static HRESULT STDMETHODCALLTYPE at_name(void *p, HSTRING *out) { WNode *w = FROM(p, vt_a); BSTR b = 0; HRESULT hr = w->n->lpVtbl->get_nodeName(w->n, &b); return give_str(hr, b, out); }
static HRESULT STDMETHODCALLTYPE at_specified(void *p, Bool8 *out)
{
    WNode *w = FROM(p, vt_a);
    VARIANT_BOOL b = VARIANT_TRUE;
    HRESULT hr = w->n->lpVtbl->get_specified(w->n, &b);
    if (!out) return E_POINTER;
    *out = b ? 1 : 0;
    return FAILED(hr) ? hr : S_OK;
}
static HRESULT STDMETHODCALLTYPE at_value(void *p, HSTRING *out) { WNode *w = FROM(p, vt_a); BSTR b = 0; HRESULT hr = w->n->lpVtbl->get_text(w->n, &b); return give_str(hr, b, out); }
static HRESULT STDMETHODCALLTYPE at_put_value(void *p, HSTRING value)
{
    WNode *w = FROM(p, vt_a);
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BSTR;
    v.bstrVal = hs_bstr(value);
    HRESULT hr = v.bstrVal ? w->n->lpVtbl->put_nodeValue(w->n, v) : E_OUTOFMEMORY;
    VariantClear(&v);
    return hr;
}
static const void *const attr_vt[] = { HEAD(vt_a), (void *)at_name, (void *)at_specified, (void *)at_value, (void *)at_put_value };

/* ---- IXmlCharacterData and IXmlText ---- */
#define CD(p) WNode *w = FROM(p, vt_a); IXMLDOMCharacterData *c = (IXMLDOMCharacterData *)w->n; (void)w
static HRESULT STDMETHODCALLTYPE cd_get(void *p, HSTRING *out) { CD(p); BSTR b = 0; HRESULT hr = c->lpVtbl->get_data(c, &b); return give_str(hr, b, out); }
static HRESULT STDMETHODCALLTYPE cd_put(void *p, HSTRING v) { CD(p); BSTR b = hs_bstr(v); HRESULT hr = b ? c->lpVtbl->put_data(c, b) : E_OUTOFMEMORY; SysFreeString(b); return hr; }
static HRESULT STDMETHODCALLTYPE cd_length(void *p, UINT32 *out)
{
    CD(p);
    LONG n = 0;
    HRESULT hr = c->lpVtbl->get_length(c, &n);
    if (!out) return E_POINTER;
    *out = (UINT32)n;
    return hr;
}
static HRESULT STDMETHODCALLTYPE cd_substring(void *p, UINT32 off, UINT32 count, HSTRING *out)
{
    CD(p);
    BSTR b = 0;
    HRESULT hr = c->lpVtbl->substringData(c, (LONG)off, (LONG)count, &b);
    return give_str(hr, b, out);
}
static HRESULT STDMETHODCALLTYPE cd_append(void *p, HSTRING v) { CD(p); BSTR b = hs_bstr(v); HRESULT hr = b ? c->lpVtbl->appendData(c, b) : E_OUTOFMEMORY; SysFreeString(b); return hr; }
static HRESULT STDMETHODCALLTYPE cd_insert(void *p, UINT32 off, HSTRING v) { CD(p); BSTR b = hs_bstr(v); HRESULT hr = b ? c->lpVtbl->insertData(c, (LONG)off, b) : E_OUTOFMEMORY; SysFreeString(b); return hr; }
static HRESULT STDMETHODCALLTYPE cd_delete(void *p, UINT32 off, UINT32 count) { CD(p); return c->lpVtbl->deleteData(c, (LONG)off, (LONG)count); }
static HRESULT STDMETHODCALLTYPE cd_replace(void *p, UINT32 off, UINT32 count, HSTRING v)
{
    CD(p);
    BSTR b = hs_bstr(v);
    HRESULT hr = b ? c->lpVtbl->replaceData(c, (LONG)off, (LONG)count, b) : E_OUTOFMEMORY;
    SysFreeString(b);
    return hr;
}
static const void *const chardata_vt[] = {
    HEAD(vt_a), (void *)cd_get, (void *)cd_put, (void *)cd_length, (void *)cd_substring, (void *)cd_append,
    (void *)cd_insert, (void *)cd_delete, (void *)cd_replace };

static HRESULT STDMETHODCALLTYPE tx_split(void *p, UINT32 off, void **out)
{
    WNode *w = FROM(p, vt_b);
    IXMLDOMText *t = (IXMLDOMText *)w->n, *x = 0;
    HRESULT hr = t->lpVtbl->splitText(t, (LONG)off, &x);
    return give_node(hr, x, &IID_IXmlText, out);
}
static const void *const text_vt[] = { HEAD(vt_b), (void *)tx_split };

/* ---- IXmlProcessingInstruction, IXmlDocumentType ---- */
static HRESULT STDMETHODCALLTYPE pi_target(void *p, HSTRING *out) { WNode *w = FROM(p, vt_a); IXMLDOMProcessingInstruction *i = (void *)w->n; BSTR b = 0; HRESULT hr = i->lpVtbl->get_target(i, &b); return give_str(hr, b, out); }
static HRESULT STDMETHODCALLTYPE pi_data(void *p, HSTRING *out) { WNode *w = FROM(p, vt_a); IXMLDOMProcessingInstruction *i = (void *)w->n; BSTR b = 0; HRESULT hr = i->lpVtbl->get_data(i, &b); return give_str(hr, b, out); }
static HRESULT STDMETHODCALLTYPE pi_put_data(void *p, HSTRING v)
{
    WNode *w = FROM(p, vt_a);
    IXMLDOMProcessingInstruction *i = (void *)w->n;
    BSTR b = hs_bstr(v);
    HRESULT hr = b ? i->lpVtbl->put_data(i, b) : E_OUTOFMEMORY;
    SysFreeString(b);
    return hr;
}
static const void *const pi_vt[] = { HEAD(vt_a), (void *)pi_target, (void *)pi_data, (void *)pi_put_data };

static HRESULT STDMETHODCALLTYPE dt_name(void *p, HSTRING *out) { WNode *w = FROM(p, vt_a); IXMLDOMDocumentType *t = (void *)w->n; BSTR b = 0; HRESULT hr = t->lpVtbl->get_name(t, &b); return give_str(hr, b, out); }
static HRESULT STDMETHODCALLTYPE dt_entities(void *p, void **out) { WNode *w = FROM(p, vt_a); IXMLDOMDocumentType *t = (void *)w->n; IXMLDOMNamedNodeMap *m = 0; HRESULT hr = t->lpVtbl->get_entities(t, &m); return list_wrap(hr, m, TRUE, out); }
static HRESULT STDMETHODCALLTYPE dt_notations(void *p, void **out) { WNode *w = FROM(p, vt_a); IXMLDOMDocumentType *t = (void *)w->n; IXMLDOMNamedNodeMap *m = 0; HRESULT hr = t->lpVtbl->get_notations(t, &m); return list_wrap(hr, m, TRUE, out); }
static const void *const doctype_vt[] = { HEAD(vt_a), (void *)dt_name, (void *)dt_entities, (void *)dt_notations };

/* ---- XmlDomImplementation ---- */
typedef struct { const void *const *vt; } Impl;
static HRESULT STDMETHODCALLTYPE impl_qi(Impl *o, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (!is_base(iid) && !IsEqualGUID(iid, &IID_IXmlDomImplementation)) { *out = 0; return E_NOINTERFACE; }
    *out = o;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE impl_ref(Impl *o) { (void)o; return 1; }
static HRESULT STDMETHODCALLTYPE impl_name(Impl *o, HSTRING *n) { (void)o; return named(L"Windows.Data.Xml.Dom.XmlDomImplementation", n); }
static HRESULT STDMETHODCALLTYPE impl_has(Impl *o, HSTRING feature, void *version, Bool8 *out)
{
    (void)o;
    (void)version;
    if (!out) return E_POINTER;
    UINT32 n = 0;
    const WCHAR *f = WindowsGetStringRawBuffer(feature, &n);
    *out = f && n == 3 && !_wcsnicmp(f, L"XML", 3);
    return S_OK;
}
static const void *const impl_vt[] = { (void *)impl_qi, (void *)impl_ref, (void *)impl_ref, (void *)no_iids, (void *)impl_name, (void *)base_trust, (void *)impl_has };
static Impl g_impl = { impl_vt };

/* ---- IXmlDocument ---- */
#define D(p) WNode *w = FROM(p, vt_a); IXMLDOMDocument3 *d = (IXMLDOMDocument3 *)w->n; (void)w
static HRESULT STDMETHODCALLTYPE doc_doctype(void *p, void **out) { D(p); IXMLDOMDocumentType *t = 0; HRESULT hr = d->lpVtbl->get_doctype(d, &t); return give_node(hr, t, &IID_IXmlDocumentType, out); }
static HRESULT STDMETHODCALLTYPE doc_impl(void *p, void **out) { (void)p; if (!out) return E_POINTER; *out = &g_impl; return S_OK; }
static HRESULT STDMETHODCALLTYPE doc_element(void *p, void **out) { D(p); IXMLDOMElement *e = 0; HRESULT hr = d->lpVtbl->get_documentElement(d, &e); return give_node(hr, e, &IID_IXmlElement, out); }
#define DOC_CREATE(fn, m, T, iid) \
    static HRESULT STDMETHODCALLTYPE fn(void *p, HSTRING s, void **out) \
    { D(p); BSTR b = hs_bstr(s); T *x = 0; HRESULT hr = b ? d->lpVtbl->m(d, b, &x) : E_OUTOFMEMORY; SysFreeString(b); return give_node(hr, x, iid, out); }
DOC_CREATE(doc_create_element, createElement, IXMLDOMElement, &IID_IXmlElement)
DOC_CREATE(doc_create_text, createTextNode, IXMLDOMText, &IID_IXmlText)
DOC_CREATE(doc_create_comment, createComment, IXMLDOMComment, &IID_IXmlComment)
DOC_CREATE(doc_create_attr, createAttribute, IXMLDOMAttribute, &IID_IXmlAttribute)
DOC_CREATE(doc_create_entref, createEntityReference, IXMLDOMEntityReference, &IID_IXmlEntityReference)
DOC_CREATE(doc_create_cdata, createCDATASection, IXMLDOMCDATASection, &IID_IXmlCDataSection)
static HRESULT STDMETHODCALLTYPE doc_create_fragment(void *p, void **out) { D(p); IXMLDOMDocumentFragment *f = 0; HRESULT hr = d->lpVtbl->createDocumentFragment(d, &f); return give_node(hr, f, &IID_IXmlDocumentFragment, out); }
static HRESULT STDMETHODCALLTYPE doc_create_pi(void *p, HSTRING target, HSTRING data, void **out)
{
    D(p);
    BSTR t = hs_bstr(target), s = hs_bstr(data);
    IXMLDOMProcessingInstruction *x = 0;
    HRESULT hr = t && s ? d->lpVtbl->createProcessingInstruction(d, t, s, &x) : E_OUTOFMEMORY;
    SysFreeString(t);
    SysFreeString(s);
    return give_node(hr, x, &IID_IXmlProcessingInstruction, out);
}
static HRESULT STDMETHODCALLTYPE doc_by_tag(void *p, HSTRING name, void **out)
{
    D(p);
    BSTR b = hs_bstr(name);
    IXMLDOMNodeList *l = 0;
    HRESULT hr = b ? d->lpVtbl->getElementsByTagName(d, b, &l) : E_OUTOFMEMORY;
    SysFreeString(b);
    return list_wrap(hr, l, FALSE, out);
}
static HRESULT STDMETHODCALLTYPE doc_uri(void *p, HSTRING *out)
{
    D(p);
    BSTR b = 0;
    HRESULT hr = d->lpVtbl->get_url(d, &b);
    return give_str(hr == S_FALSE ? S_OK : hr, b, out);
}
static HRESULT create_ns(WNode *w, DOMNodeType type, void *ns, HSTRING qname, REFIID iid, void **out)
{
    IXMLDOMDocument3 *d = (IXMLDOMDocument3 *)w->n;
    BSTR uri = 0;
    HRESULT hr = unbox_bstr(ns, &uri);
    if (FAILED(hr)) return hr;
    if (!uri) uri = SysAllocString(L"");
    BSTR name = hs_bstr(qname);
    VARIANT t;
    VariantInit(&t);
    t.vt = VT_I4;
    t.lVal = type;
    IXMLDOMNode *x = 0;
    hr = uri && name ? d->lpVtbl->createNode(d, t, name, uri, &x) : E_OUTOFMEMORY;
    SysFreeString(uri);
    SysFreeString(name);
    return give_node(hr, x, iid, out);
}
static HRESULT STDMETHODCALLTYPE doc_create_attr_ns(void *p, void *ns, HSTRING q, void **out) { return create_ns(FROM(p, vt_a), NODE_ATTRIBUTE, ns, q, &IID_IXmlAttribute, out); }
static HRESULT STDMETHODCALLTYPE doc_create_element_ns(void *p, void *ns, HSTRING q, void **out) { return create_ns(FROM(p, vt_a), NODE_ELEMENT, ns, q, &IID_IXmlElement, out); }
static HRESULT STDMETHODCALLTYPE doc_by_id(void *p, HSTRING id, void **out)
{
    D(p);
    BSTR b = hs_bstr(id);
    IXMLDOMNode *x = 0;
    HRESULT hr = b ? d->lpVtbl->nodeFromID(d, b, &x) : E_OUTOFMEMORY;
    SysFreeString(b);
    return give_node(hr, x, &IID_IXmlElement, out);
}
static HRESULT STDMETHODCALLTYPE doc_import(void *p, void *node, Bool8 deep, void **out)
{
    D(p);
    IXMLDOMNode *n = arg_node(node), *x = 0;
    HRESULT hr = n ? d->lpVtbl->importNode(d, n, deep ? VARIANT_TRUE : VARIANT_FALSE, &x) : E_INVALIDARG;
    com_release(n);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static const void *const document_vt[] = {
    HEAD(vt_a), (void *)doc_doctype, (void *)doc_impl, (void *)doc_element, (void *)doc_create_element,
    (void *)doc_create_fragment, (void *)doc_create_text, (void *)doc_create_comment, (void *)doc_create_pi,
    (void *)doc_create_attr, (void *)doc_create_entref, (void *)doc_by_tag, (void *)doc_create_cdata, (void *)doc_uri,
    (void *)doc_create_attr_ns, (void *)doc_create_element_ns, (void *)doc_by_id, (void *)doc_import };

/* ---- IXmlDocumentIO ---- */
typedef struct LoadSettings {
    const void *const *vt;
    LONG refs;
    UINT32 max_depth;
    Bool8 prohibit_dtd, resolve, validate, whitespace;
} LoadSettings;

static void set_flag(IXMLDOMDocument3 *d, const WCHAR *name, BOOL on)
{
    BSTR b = SysAllocString(name);
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BOOL;
    v.boolVal = on ? VARIANT_TRUE : VARIANT_FALSE;
    if (b) d->lpVtbl->setProperty(d, b, v);
    SysFreeString(b);
}

/* a settings object's values (any IXmlLoadSettings: its getters by slot) */
static void apply_settings(IXMLDOMDocument3 *d, void *settings)
{
    LoadSettings s = { 0, 0, 256, 1, 0, 0, 1 };   /* (Windows' defaults) */
    if (settings) {
        void *ls = 0;
        if (SUCCEEDED(((QiFn)SLOT(settings, 0))(settings, &IID_IXmlLoadSettings, &ls))) {
            ((HRESULT (STDMETHODCALLTYPE *)(void *, UINT32 *))SLOT(ls, 6))(ls, &s.max_depth);
            ((HRESULT (STDMETHODCALLTYPE *)(void *, Bool8 *))SLOT(ls, 8))(ls, &s.prohibit_dtd);
            ((HRESULT (STDMETHODCALLTYPE *)(void *, Bool8 *))SLOT(ls, 10))(ls, &s.resolve);
            ((HRESULT (STDMETHODCALLTYPE *)(void *, Bool8 *))SLOT(ls, 12))(ls, &s.validate);
            ((HRESULT (STDMETHODCALLTYPE *)(void *, Bool8 *))SLOT(ls, 14))(ls, &s.whitespace);
            obj_release(ls);
        }
    }
    d->lpVtbl->put_validateOnParse(d, s.validate ? VARIANT_TRUE : VARIANT_FALSE);
    d->lpVtbl->put_resolveExternals(d, s.resolve ? VARIANT_TRUE : VARIANT_FALSE);
    d->lpVtbl->put_preserveWhiteSpace(d, s.whitespace ? VARIANT_TRUE : VARIANT_FALSE);
    set_flag(d, L"ProhibitDTD", s.prohibit_dtd);
    BSTR b = SysAllocString(L"MaxElementDepth");
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = (LONG)s.max_depth;
    if (b) d->lpVtbl->setProperty(d, b, v);
    SysFreeString(b);
}

static HRESULT load(WNode *w, HSTRING xml, void *settings)
{
    IXMLDOMDocument3 *d = (IXMLDOMDocument3 *)w->n;
    apply_settings(d, settings);
    BSTR b = hs_bstr(xml);
    if (!b) return E_OUTOFMEMORY;
    VARIANT_BOOL ok = VARIANT_FALSE;
    HRESULT hr = d->lpVtbl->loadXML(d, b, &ok);
    SysFreeString(b);
    if (FAILED(hr)) return hr;
    if (ok) return S_OK;
    IXMLDOMParseError *e = 0;
    LONG code = 0;
    if (SUCCEEDED(d->lpVtbl->get_parseError(d, &e)) && e) {
        e->lpVtbl->get_errorCode(e, &code);
        e->lpVtbl->Release(e);
    }
    return code < 0 ? (HRESULT)code : XML_E_BADXML;
}
static HRESULT STDMETHODCALLTYPE io_load(void *p, HSTRING xml) { return load(FROM(p, vt_b), xml, 0); }
static HRESULT STDMETHODCALLTYPE io_load_with(void *p, HSTRING xml, void *settings) { return load(FROM(p, vt_b), xml, settings); }
static HRESULT STDMETHODCALLTYPE io_save(void *p, void *file, void **op) { (void)p; (void)file; if (op) *op = 0; return E_NOTIMPL; }
static const void *const docio_vt[] = { HEAD(vt_b), (void *)io_load, (void *)io_load_with, (void *)io_save };

/* ---- XmlNodeList and XmlNamedNodeMap ---- */
typedef struct List {
    const void *const *vt_list;          /* IXmlNodeList or IXmlNamedNodeMap */
    const void *const *vt_view;          /* IVectorView<IXmlNode> */
    const void *const *vt_iter;          /* IIterable<IXmlNode> */
    LONG refs;
    BOOL map;
    IXMLDOMNodeList *l;
    IXMLDOMNamedNodeMap *m;
} List;
#define LFROM(p, f) ((List *)((char *)(p) - offsetof(List, f)))
static const void *const nodelist_vt[], *const nodemap_vt[], *const view_vt[], *const iterable_vt[];

static HRESULT STDMETHODCALLTYPE ls_qi(List *o, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    *out = 0;
    void *p = 0;
    if (is_base(iid)) p = &o->vt_list;
    else if (IsEqualGUID(iid, o->map ? &IID_IXmlNamedNodeMap : &IID_IXmlNodeList)) p = &o->vt_list;
    else if (IsEqualGUID(iid, &IID_IVectorView_XmlNode)) p = &o->vt_view;
    else if (IsEqualGUID(iid, &IID_IIterable_XmlNode)) p = &o->vt_iter;
    if (!p) return E_NOINTERFACE;
    InterlockedIncrement(&o->refs);
    *out = p;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE ls_addref(List *o) { return (ULONG)InterlockedIncrement(&o->refs); }
static ULONG STDMETHODCALLTYPE ls_release(List *o)
{
    LONG r = InterlockedDecrement(&o->refs);
    if (!r) {
        com_release(o->l);
        com_release(o->m);
        mem_free(o);
        InterlockedDecrement(&g_objects);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE ls_name(List *o, HSTRING *n)
{
    return named(o->map ? L"Windows.Data.Xml.Dom.XmlNamedNodeMap" : L"Windows.Data.Xml.Dom.XmlNodeList", n);
}
#define LIST_THUNKS(f) \
    static HRESULT STDMETHODCALLTYPE f##_lqi(void *p, REFIID i, void **o) { return ls_qi(LFROM(p, f), i, o); } \
    static ULONG STDMETHODCALLTYPE f##_laddref(void *p) { return ls_addref(LFROM(p, f)); } \
    static ULONG STDMETHODCALLTYPE f##_lrelease(void *p) { return ls_release(LFROM(p, f)); } \
    static HRESULT STDMETHODCALLTYPE f##_lname(void *p, HSTRING *n) { return ls_name(LFROM(p, f), n); }
#define LHEAD(f) (void *)f##_lqi, (void *)f##_laddref, (void *)f##_lrelease, (void *)no_iids, (void *)f##_lname, (void *)base_trust
LIST_THUNKS(vt_list)
LIST_THUNKS(vt_view)
LIST_THUNKS(vt_iter)

static HRESULT list_wrap(HRESULT hr, void *l, BOOL map, void **out)
{
    if (!out) { com_release(l); return E_POINTER; }
    *out = 0;
    if (FAILED(hr) || !l) { com_release(l); return FAILED(hr) ? hr : S_OK; }
    List *o = mem_alloc(sizeof *o);
    if (!o) { com_release(l); return E_OUTOFMEMORY; }
    memset(o, 0, sizeof *o);
    o->vt_list = map ? nodemap_vt : nodelist_vt;
    o->vt_view = view_vt;
    o->vt_iter = iterable_vt;
    o->refs = 1;
    o->map = map;
    if (map) o->m = l;
    else o->l = l;
    InterlockedIncrement(&g_objects);
    *out = &o->vt_list;
    return S_OK;
}

static UINT32 ls_count(List *o)
{
    LONG n = 0;
    if (o->map) o->m->lpVtbl->get_length(o->m, &n);
    else o->l->lpVtbl->get_length(o->l, &n);
    return n > 0 ? (UINT32)n : 0;
}
static HRESULT ls_item(List *o, UINT32 i, IXMLDOMNode **out)
{
    *out = 0;
    if (i >= ls_count(o)) return E_BOUNDS_;
    return o->map ? o->m->lpVtbl->get_item(o->m, (LONG)i, out) : o->l->lpVtbl->get_item(o->l, (LONG)i, out);
}

/* IXmlNodeList */
static HRESULT STDMETHODCALLTYPE nl_length(void *p, UINT32 *out) { if (!out) return E_POINTER; *out = ls_count(LFROM(p, vt_list)); return S_OK; }
static HRESULT STDMETHODCALLTYPE nl_item(void *p, UINT32 i, void **out)
{
    IXMLDOMNode *x = 0;
    HRESULT hr = ls_item(LFROM(p, vt_list), i, &x);
    return give_node(hr == E_BOUNDS_ ? S_OK : hr, x, &IID_IXmlNode, out);   /* (past the end: null) */
}
static const void *const nodelist_vt[] = { LHEAD(vt_list), (void *)nl_length, (void *)nl_item };

/* IXmlNamedNodeMap */
#define M(p) List *o = LFROM(p, vt_list); IXMLDOMNamedNodeMap *m = o->m
static HRESULT STDMETHODCALLTYPE nm_get(void *p, HSTRING name, void **out)
{
    M(p);
    BSTR b = hs_bstr(name);
    IXMLDOMNode *x = 0;
    HRESULT hr = b ? m->lpVtbl->getNamedItem(m, b, &x) : E_OUTOFMEMORY;
    SysFreeString(b);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE nm_set(void *p, void *node, void **out)
{
    M(p);
    IXMLDOMNode *n = arg_node(node), *x = 0;
    HRESULT hr = n ? m->lpVtbl->setNamedItem(m, n, &x) : E_INVALIDARG;
    com_release(n);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE nm_remove(void *p, HSTRING name, void **out)
{
    M(p);
    BSTR b = hs_bstr(name);
    IXMLDOMNode *x = 0;
    HRESULT hr = b ? m->lpVtbl->removeNamedItem(m, b, &x) : E_OUTOFMEMORY;
    SysFreeString(b);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT nm_qualified(IXMLDOMNamedNodeMap *m, void *ns, HSTRING name, BOOL remove, void **out)
{
    BSTR uri = 0;
    HRESULT hr = unbox_bstr(ns, &uri);
    if (FAILED(hr)) return hr;
    if (!uri) uri = SysAllocString(L"");
    BSTR b = hs_bstr(name);
    IXMLDOMNode *x = 0;
    if (!uri || !b) hr = E_OUTOFMEMORY;
    else hr = remove ? m->lpVtbl->removeQualifiedItem(m, b, uri, &x) : m->lpVtbl->getQualifiedItem(m, b, uri, &x);
    SysFreeString(uri);
    SysFreeString(b);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE nm_get_ns(void *p, void *ns, HSTRING name, void **out) { M(p); (void)o; return nm_qualified(m, ns, name, FALSE, out); }
static HRESULT STDMETHODCALLTYPE nm_remove_ns(void *p, void *ns, HSTRING name, void **out) { M(p); (void)o; return nm_qualified(m, ns, name, TRUE, out); }
static const void *const nodemap_vt[] = {
    LHEAD(vt_list), (void *)nl_length, (void *)nl_item, (void *)nm_get, (void *)nm_set, (void *)nm_remove,
    (void *)nm_get_ns, (void *)nm_remove_ns, (void *)nm_set };

/* IVectorView<IXmlNode> */
static HRESULT STDMETHODCALLTYPE vv_get_at(void *p, UINT32 i, void **out)
{
    IXMLDOMNode *x = 0;
    HRESULT hr = ls_item(LFROM(p, vt_view), i, &x);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE vv_size(void *p, UINT32 *out) { if (!out) return E_POINTER; *out = ls_count(LFROM(p, vt_view)); return S_OK; }
static xmlNodePtr raw_node(IXMLDOMNode *n)
{
    Node *x = node_from_iface(n);
    return x ? node_x(x) : 0;
}
static HRESULT STDMETHODCALLTYPE vv_index_of(void *p, void *value, UINT32 *index, Bool8 *found)
{
    List *o = LFROM(p, vt_view);
    if (!index || !found) return E_POINTER;
    *index = 0;
    *found = 0;
    IXMLDOMNode *v = arg_node(value);
    xmlNodePtr want = v ? raw_node(v) : 0;
    com_release(v);
    if (!want) return S_OK;
    UINT32 n = ls_count(o);
    for (UINT32 i = 0; i < n; i++) {
        IXMLDOMNode *x = 0;
        if (FAILED(ls_item(o, i, &x))) break;
        BOOL same = raw_node(x) == want;
        com_release(x);
        if (same) { *index = i; *found = 1; break; }
    }
    return S_OK;
}
static HRESULT get_many(List *o, UINT32 start, UINT32 cap, void **items, UINT32 *actual)
{
    if (!actual || (cap && !items)) return E_POINTER;
    *actual = 0;
    UINT32 n = ls_count(o);
    if (start > n) return E_BOUNDS_;
    for (UINT32 i = start; i < n && *actual < cap; i++) {
        IXMLDOMNode *x = 0;
        HRESULT hr = ls_item(o, i, &x);
        hr = give_node(hr, x, &IID_IXmlNode, &items[*actual]);
        if (FAILED(hr)) {
            while (*actual) obj_release(items[--*actual]);
            return hr;
        }
        ++*actual;
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE vv_get_many(void *p, UINT32 start, UINT32 cap, void **items, UINT32 *actual)
{
    return get_many(LFROM(p, vt_view), start, cap, items, actual);
}
static const void *const view_vt[] = { LHEAD(vt_view), (void *)vv_get_at, (void *)vv_size, (void *)vv_index_of, (void *)vv_get_many };

/* IIterable<IXmlNode> and its IIterator<IXmlNode> */
typedef struct Iter {
    const void *const *vt;
    LONG refs;
    List *list;
    UINT32 i;
} Iter;
static HRESULT STDMETHODCALLTYPE it_qi(Iter *it, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (!is_base(iid) && !IsEqualGUID(iid, &IID_IIterator_XmlNode)) { *out = 0; return E_NOINTERFACE; }
    InterlockedIncrement(&it->refs);
    *out = it;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE it_addref(Iter *it) { return (ULONG)InterlockedIncrement(&it->refs); }
static ULONG STDMETHODCALLTYPE it_release(Iter *it)
{
    LONG r = InterlockedDecrement(&it->refs);
    if (!r) {
        ls_release(it->list);
        mem_free(it);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE it_name(Iter *it, HSTRING *n) { (void)it; return named(L"Windows.Foundation.Collections.IIterator`1<Windows.Data.Xml.Dom.IXmlNode>", n); }
static HRESULT STDMETHODCALLTYPE it_current(Iter *it, void **out)
{
    IXMLDOMNode *x = 0;
    HRESULT hr = ls_item(it->list, it->i, &x);
    return give_node(hr, x, &IID_IXmlNode, out);
}
static HRESULT STDMETHODCALLTYPE it_has(Iter *it, Bool8 *out) { if (!out) return E_POINTER; *out = it->i < ls_count(it->list); return S_OK; }
static HRESULT STDMETHODCALLTYPE it_next(Iter *it, Bool8 *out)
{
    if (!out) return E_POINTER;
    UINT32 n = ls_count(it->list);
    if (it->i < n) it->i++;
    *out = it->i < n;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE it_many(Iter *it, UINT32 cap, void **items, UINT32 *actual)
{
    HRESULT hr = get_many(it->list, it->i, cap, items, actual);
    if (SUCCEEDED(hr)) it->i += *actual;
    return hr;
}
static const void *const iterator_vt[] = { (void *)it_qi, (void *)it_addref, (void *)it_release, (void *)no_iids, (void *)it_name,
                                           (void *)base_trust, (void *)it_current, (void *)it_has, (void *)it_next, (void *)it_many };
static HRESULT STDMETHODCALLTYPE ib_first(void *p, void **out)
{
    if (!out) return E_POINTER;
    *out = 0;
    Iter *it = mem_alloc(sizeof *it);
    if (!it) return E_OUTOFMEMORY;
    it->vt = iterator_vt;
    it->refs = 1;
    it->list = LFROM(p, vt_iter);
    it->i = 0;
    ls_addref(it->list);
    *out = it;
    return S_OK;
}
static const void *const iterable_vt[] = { LHEAD(vt_iter), (void *)ib_first };

/* ---- XmlLoadSettings ---- */
static HRESULT STDMETHODCALLTYPE st_qi(LoadSettings *s, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (!is_base(iid) && !IsEqualGUID(iid, &IID_IXmlLoadSettings)) { *out = 0; return E_NOINTERFACE; }
    InterlockedIncrement(&s->refs);
    *out = s;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE st_addref(LoadSettings *s) { return (ULONG)InterlockedIncrement(&s->refs); }
static ULONG STDMETHODCALLTYPE st_release(LoadSettings *s)
{
    LONG r = InterlockedDecrement(&s->refs);
    if (!r) { mem_free(s); InterlockedDecrement(&g_objects); }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE st_name(LoadSettings *s, HSTRING *n) { (void)s; return named(L"Windows.Data.Xml.Dom.XmlLoadSettings", n); }
static HRESULT STDMETHODCALLTYPE st_get_depth(LoadSettings *s, UINT32 *v) { if (!v) return E_POINTER; *v = s->max_depth; return S_OK; }
static HRESULT STDMETHODCALLTYPE st_put_depth(LoadSettings *s, UINT32 v) { s->max_depth = v; return S_OK; }
#define ST_FLAG(f) \
    static HRESULT STDMETHODCALLTYPE st_get_##f(LoadSettings *s, Bool8 *v) { if (!v) return E_POINTER; *v = s->f; return S_OK; } \
    static HRESULT STDMETHODCALLTYPE st_put_##f(LoadSettings *s, Bool8 v) { s->f = v ? 1 : 0; return S_OK; }
ST_FLAG(prohibit_dtd)
ST_FLAG(resolve)
ST_FLAG(validate)
ST_FLAG(whitespace)
static const void *const settings_vt[] = {
    (void *)st_qi, (void *)st_addref, (void *)st_release, (void *)no_iids, (void *)st_name, (void *)base_trust,
    (void *)st_get_depth, (void *)st_put_depth, (void *)st_get_prohibit_dtd, (void *)st_put_prohibit_dtd,
    (void *)st_get_resolve, (void *)st_put_resolve, (void *)st_get_validate, (void *)st_put_validate,
    (void *)st_get_whitespace, (void *)st_put_whitespace };

/* ---- the activation factories ---- */
typedef struct { const void *const *vt; int cls; } WFactory;
enum { CLS_DOCUMENT, CLS_SETTINGS };
static HRESULT STDMETHODCALLTYPE wf_qi(WFactory *f, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (!is_base(iid) && !IsEqualGUID(iid, &IID_IActivationFactory_x)) { *out = 0; return E_NOINTERFACE; }
    *out = f;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE wf_ref(WFactory *f) { (void)f; return 1; }
static HRESULT STDMETHODCALLTYPE wf_name(WFactory *f, HSTRING *n)
{
    return named(f->cls == CLS_DOCUMENT ? L"Windows.Data.Xml.Dom.XmlDocument" : L"Windows.Data.Xml.Dom.XmlLoadSettings", n);
}
static HRESULT STDMETHODCALLTYPE wf_activate(WFactory *f, void **out)
{
    if (!out) return E_POINTER;
    *out = 0;
    if (f->cls == CLS_SETTINGS) {
        LoadSettings *s = mem_alloc(sizeof *s);
        if (!s) return E_OUTOFMEMORY;
        LoadSettings init = { settings_vt, 1, 256, 1, 0, 0, 1 };
        *s = init;
        InterlockedIncrement(&g_objects);
        *out = s;
        return S_OK;
    }
    IXMLDOMDocument3 *d = 0;
    HRESULT hr = doc_create(6, TRUE, &IID_IXMLDOMDocument3, (void **)&d);
    if (FAILED(hr)) return hr;
    apply_settings(d, 0);
    return give_node(S_OK, d, &IID_IXmlDocument, out);
}
static const void *const wfactory_vt[] = { (void *)wf_qi, (void *)wf_ref, (void *)wf_ref, (void *)no_iids, (void *)wf_name,
                                           (void *)base_trust, (void *)wf_activate };
static WFactory g_doc_factory = { wfactory_vt, CLS_DOCUMENT }, g_settings_factory = { wfactory_vt, CLS_SETTINGS };

static BOOL name_is(HSTRING h, const WCHAR *s)
{
    UINT32 n = 0;
    const WCHAR *p = WindowsGetStringRawBuffer(h, &n);
    return p && n == wcslen(s) && !memcmp(p, s, n * sizeof(WCHAR));
}

__declspec(dllexport) HRESULT WINAPI DllGetActivationFactory(HSTRING cls, void **factory)
{
    if (!factory) return E_POINTER;
    *factory = 0;
    if (name_is(cls, L"Windows.Data.Xml.Dom.XmlDocument")) *factory = &g_doc_factory;
    else if (name_is(cls, L"Windows.Data.Xml.Dom.XmlLoadSettings")) *factory = &g_settings_factory;
    else return CLASS_E_CLASSNOTAVAILABLE;
    return S_OK;
}
