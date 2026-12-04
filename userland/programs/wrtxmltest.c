/* wrtxmltest.exe — Windows.Data.Xml.Dom (msxml6.dll), the Windows
 * Runtime's XML DOM that notification XML is built with (Firefox,
 * Thunderbird, Chromium and Electron make their toasts' content with it),
 * 64- and 32-bit.
 *
 * XmlDocument activates (the registry's ActivatableClassId key) and loads
 * a toast's XML (IXmlDocumentIO::LoadXml); GetElementsByTagName, the
 * document element's tag and attributes (a missing one reads as the empty
 * string), InnerText, a text node's boxed NodeValue, the class names;
 * elements, attributes and text added (CreateElement, SetAttribute,
 * CreateTextNode, AppendChild) and removed serialize back (GetXml);
 * XPath through IXmlNodeSelector; the lists as IVectorView and
 * IIterable; the attribute map; namespaced elements (CreateElementNS:
 * NamespaceUri, LocalName, Prefix); XmlLoadSettings' white space; and a
 * parse error's code.
 */
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>
#include <roapi.h>

static int pass, fail;
#define CHECK(what, cond) do { if (cond) pass++; else { fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); fflush(stdout); } } while (0)
#define VT(o, i, T) ((T)((void **)*(void **)(o))[i])
typedef ULONG (STDMETHODCALLTYPE *Rel_t)(void *);
typedef HRESULT (STDMETHODCALLTYPE *QI_t)(void *, const GUID *, void **);
typedef HRESULT (STDMETHODCALLTYPE *Get_t)(void *, void *);
typedef HRESULT (STDMETHODCALLTYPE *Str_t)(void *, HSTRING);
typedef HRESULT (STDMETHODCALLTYPE *StrOut_t)(void *, HSTRING, void *);
typedef HRESULT (STDMETHODCALLTYPE *StrStr_t)(void *, HSTRING, HSTRING);
typedef HRESULT (STDMETHODCALLTYPE *ObjOut_t)(void *, void *, void *);
typedef HRESULT (STDMETHODCALLTYPE *IdxOut_t)(void *, UINT32, void *);
#define RELEASE(o) do { if (o) VT(o, 2, Rel_t)(o); (o) = NULL; } while (0)
#define QI(o, iid, out) VT(o, 0, QI_t)(o, iid, (void **)(out))

static const GUID IID_IXmlNode_ = { 0x1C741D59, 0x2122, 0x47D5, { 0xA8, 0x56, 0x83, 0xF3, 0xD4, 0x21, 0x48, 0x75 } };
static const GUID IID_IXmlNodeSerializer_ = { 0x5CC5B382, 0xE6DD, 0x4991, { 0xAB, 0xEF, 0x06, 0xD8, 0xD2, 0xE7, 0xBD, 0x0C } };
static const GUID IID_IXmlNodeSelector_ = { 0x63DBBA8B, 0xD0DB, 0x4FE1, { 0xB7, 0x45, 0xF9, 0x43, 0x3A, 0xFD, 0xC2, 0x5B } };
static const GUID IID_IXmlDocument_ = { 0xF7F3A506, 0x1E87, 0x42D6, { 0xBC, 0xFB, 0xB8, 0xC8, 0x09, 0xFA, 0x54, 0x94 } };
static const GUID IID_IXmlDocumentIO_ = { 0x6CD0E74E, 0xEE65, 0x4489, { 0x9E, 0xBF, 0xCA, 0x43, 0xE8, 0x7B, 0xA6, 0x37 } };
static const GUID IID_IXmlAttribute_ = { 0xAC144AA4, 0xB4F1, 0x4DB6, { 0xB2, 0x06, 0x8A, 0x22, 0xC3, 0x08, 0xDB, 0x0A } };
static const GUID IID_IXmlNamedNodeMap_ = { 0xB3A69EB0, 0xAAB0, 0x4B82, { 0xA6, 0xFA, 0xB1, 0x45, 0x3F, 0x7C, 0x02, 0x1B } };
static const GUID IID_IXmlLoadSettings_ = { 0x58AA07A8, 0xFED6, 0x46F7, { 0xB4, 0xC5, 0xFB, 0x1B, 0xA7, 0x21, 0x08, 0xD6 } };
static const GUID IID_IVectorView_XmlNode = { 0x139D959E, 0xE7B5, 0x5CB6, { 0xA5, 0x96, 0x4B, 0x54, 0x44, 0x78, 0xDA, 0x9B } };
static const GUID IID_IIterable_XmlNode = { 0xF1146FFC, 0x8C92, 0x56E8, { 0x93, 0xF1, 0x71, 0x1F, 0x86, 0x72, 0x26, 0x33 } };
static const GUID IID_IPropertyValueStatics_ = { 0x629BDBC8, 0xD932, 0x4FF4, { 0x96, 0xB9, 0x8D, 0x96, 0xC5, 0xC1, 0xE8, 0x58 } };
static const GUID IID_IPropertyValue_ = { 0x4BD682DD, 0x7554, 0x40E9, { 0x9A, 0x9B, 0x82, 0x65, 0x4E, 0xDE, 0x7E, 0x62 } };

/* slots after IInspectable's six */
enum { N_VALUE = 6, N_PUT_VALUE, N_TYPE, N_NAME, N_PARENT, N_CHILDREN, N_FIRST, N_LAST, N_PREV, N_NEXT, N_ATTRIBUTES,
       N_HAS_CHILDREN, N_OWNER, N_INSERT_BEFORE, N_REPLACE, N_REMOVE, N_APPEND, N_CLONE, N_NS, N_LOCAL, N_PREFIX };
enum { D_DOCTYPE = 6, D_IMPL, D_ELEMENT, D_CREATE_ELEMENT, D_CREATE_FRAGMENT, D_CREATE_TEXT, D_CREATE_COMMENT, D_CREATE_PI,
       D_CREATE_ATTR, D_CREATE_ENTREF, D_BY_TAG, D_CREATE_CDATA, D_URI, D_CREATE_ATTR_NS, D_CREATE_ELEMENT_NS };
enum { E_TAG = 6, E_GET_ATTR, E_SET_ATTR, E_REMOVE_ATTR };
enum { L_LENGTH = 6, L_ITEM, M_GET_NAMED };
enum { V_GET_AT = 6, V_SIZE, V_INDEX_OF };

static HSTRING hs(const WCHAR *s)
{
    HSTRING h = NULL;
    WindowsCreateString(s, (UINT32)wcslen(s), &h);
    return h;
}

static BOOL hs_is(HSTRING h, const WCHAR *s)
{
    UINT32 n = 0;
    const WCHAR *b = WindowsGetStringRawBuffer(h, &n);
    BOOL r = n == wcslen(s) && !memcmp(b ? b : L"", s, n * sizeof(WCHAR));
    if (!r) printf("  got \"%.*ls\", want \"%ls\"\n", (int)n, b ? b : L"", s);
    return r;
}

/* an HSTRING-returning getter at slot i: is it s? */
static BOOL str_is(void *o, int slot, const WCHAR *s)
{
    HSTRING h = NULL;
    HRESULT hr = VT(o, slot, Get_t)(o, &h);
    BOOL r = SUCCEEDED(hr) && hs_is(h, s);
    WindowsDeleteString(h);
    return r;
}

static BOOL xml_has(void *node, const WCHAR *s, BOOL want)
{
    void *ser = NULL;
    HSTRING h = NULL;
    if (FAILED(QI(node, &IID_IXmlNodeSerializer_, &ser))) return FALSE;
    VT(ser, 6, Get_t)(ser, &h);                  /* GetXml */
    UINT32 n = 0;
    const WCHAR *b = WindowsGetStringRawBuffer(h, &n);
    WCHAR buf[2048] = { 0 };
    if (b && n < 2048) memcpy(buf, b, n * sizeof(WCHAR));
    BOOL r = (wcsstr(buf, s) != NULL) == want;
    if (!r) printf("  xml \"%ls\" %s \"%ls\"\n", buf, want ? "lacks" : "has", s);
    WindowsDeleteString(h);
    RELEASE(ser);
    return r;
}

static BOOL inner_is(void *node, const WCHAR *s)
{
    void *ser = NULL;
    if (FAILED(QI(node, &IID_IXmlNodeSerializer_, &ser))) return FALSE;
    BOOL r = str_is(ser, 7, s);                  /* get_InnerText */
    RELEASE(ser);
    return r;
}

static UINT32 count(void *list)
{
    UINT32 n = 0;
    VT(list, L_LENGTH, Get_t)(list, &n);
    return n;
}

/* a boxed string's text (IPropertyValue::GetString) */
static BOOL boxed_is(void *box, const WCHAR *s)
{
    void *pv = NULL;
    HSTRING h = NULL;
    if (!box || FAILED(QI(box, &IID_IPropertyValue_, &pv))) { printf("  no box\n"); return FALSE; }
    VT(pv, 19, Get_t)(pv, &h);
    BOOL r = hs_is(h, s);
    WindowsDeleteString(h);
    RELEASE(pv);
    return r;
}

static void *activate(const WCHAR *name)
{
    HSTRING cls = hs(name);
    void *o = NULL;
    HRESULT hr = RoActivateInstance(cls, &o);
    if (FAILED(hr)) printf("  RoActivateInstance(%ls): %08lx\n", name, (unsigned long)hr);
    WindowsDeleteString(cls);
    return o;
}

static HRESULT load(void *doc, const WCHAR *xml, void *settings)
{
    void *io = NULL;
    if (FAILED(QI(doc, &IID_IXmlDocumentIO_, &io))) return E_NOINTERFACE;
    HSTRING h = hs(xml);
    HRESULT hr = settings ? VT(io, 7, ObjOut_t)(io, h, settings) : VT(io, 6, Str_t)(io, h);
    WindowsDeleteString(h);
    RELEASE(io);
    return hr;
}

int main(void)
{
    RoInitialize(RO_INIT_MULTITHREADED);
    void *insp = activate(L"Windows.Data.Xml.Dom.XmlDocument"), *doc = NULL;
    CHECK("XmlDocument activates", insp != NULL);
    if (!insp) { printf("wrtxmltest: %d passed, %d failed\n", pass, fail + 1); return 1; }
    CHECK("it is an IXmlDocument", SUCCEEDED(QI(insp, &IID_IXmlDocument_, &doc)));
    RELEASE(insp);
    HSTRING h = NULL;
    VT(doc, 4, Get_t)(doc, &h);                  /* GetRuntimeClassName */
    CHECK("the document's class name", hs_is(h, L"Windows.Data.Xml.Dom.XmlDocument"));
    WindowsDeleteString(h);

    /* a toast's content, as Chromium builds it */
    CHECK("LoadXml", SUCCEEDED(load(doc, L"<toast launch=\"action=open&amp;id=7\"><visual><binding template=\"ToastGeneric\">"
                                         L"<text>Title</text><text>Body line</text></binding></visual></toast>", NULL)));
    void *root = NULL, *texts = NULL, *t0 = NULL, *t1 = NULL;
    VT(doc, D_ELEMENT, Get_t)(doc, &root);
    CHECK("DocumentElement", root != NULL);
    if (!root) { printf("wrtxmltest: %d passed, %d failed\n", pass, fail); return 1; }
    CHECK("its tag", str_is(root, E_TAG, L"toast"));
    h = NULL;
    VT(root, 4, Get_t)(root, &h);
    CHECK("an element's class name", hs_is(h, L"Windows.Data.Xml.Dom.XmlElement"));
    WindowsDeleteString(h);
    HSTRING name = hs(L"launch");
    h = NULL;
    VT(root, E_GET_ATTR, StrOut_t)(root, name, &h);
    CHECK("GetAttribute (an entity unescaped)", hs_is(h, L"action=open&id=7"));
    WindowsDeleteString(h);
    WindowsDeleteString(name);
    name = hs(L"scenario");
    h = NULL;
    CHECK("GetAttribute of a missing one", SUCCEEDED(VT(root, E_GET_ATTR, StrOut_t)(root, name, &h)) && hs_is(h, L""));
    WindowsDeleteString(h);
    WindowsDeleteString(name);

    void *node = NULL;
    int type = 0;
    CHECK("an element is an IXmlNode", SUCCEEDED(QI(root, &IID_IXmlNode_, &node)));
    VT(node, N_TYPE, Get_t)(node, &type);
    CHECK("NodeType Element", type == 1);
    CHECK("NodeName", str_is(node, N_NAME, L"toast"));

    name = hs(L"text");
    VT(doc, D_BY_TAG, StrOut_t)(doc, name, &texts);
    WindowsDeleteString(name);
    CHECK("GetElementsByTagName: two", texts && count(texts) == 2);
    if (texts) {
        VT(texts, L_ITEM, IdxOut_t)(texts, 0, &t0);
        VT(texts, L_ITEM, IdxOut_t)(texts, 1, &t1);
        void *none = (void *)1;
        VT(texts, L_ITEM, IdxOut_t)(texts, 5, &none);
        CHECK("Item past the end: null", none == NULL);
    }
    CHECK("the first's InnerText", t0 && inner_is(t0, L"Title"));
    void *tn = NULL, *box = NULL;
    if (t0) VT(t0, N_FIRST, Get_t)(t0, &tn);
    if (tn) {
        VT(tn, N_TYPE, Get_t)(tn, &type);
        CHECK("a text node's NodeType", type == 3);
        VT(tn, N_VALUE, Get_t)(tn, &box);
        CHECK("its NodeValue, boxed", boxed_is(box, L"Title"));
        RELEASE(box);
        VT(node, N_VALUE, Get_t)(node, &box);
        CHECK("an element's NodeValue: null", box == NULL);
        RELEASE(box);
    } else CHECK("FirstChild", FALSE);

    /* the lists as Windows.Foundation.Collections */
    void *view = NULL, *iterable = NULL, *it = NULL;
    if (texts && SUCCEEDED(QI(texts, &IID_IVectorView_XmlNode, &view))) {
        UINT32 n = 0, at = 9;
        unsigned char found = 0;
        VT(view, V_SIZE, Get_t)(view, &n);
        CHECK("IVectorView Size", n == 2);
        void *t1n = NULL;
        if (t1) QI(t1, &IID_IXmlNode_, &t1n);
        VT(view, V_INDEX_OF, HRESULT (STDMETHODCALLTYPE *)(void *, void *, UINT32 *, unsigned char *))(view, t1n, &at, &found);
        CHECK("IndexOf the second", found && at == 1);
        RELEASE(t1n);
        void *x = NULL;
        CHECK("GetAt past the end fails", FAILED(VT(view, V_GET_AT, IdxOut_t)(view, 2, &x)) && !x);
        RELEASE(view);
    } else CHECK("IVectorView<IXmlNode>", FALSE);
    if (texts && SUCCEEDED(QI(texts, &IID_IIterable_XmlNode, &iterable))) {
        VT(iterable, 6, Get_t)(iterable, &it);   /* First */
        int seen = 0;
        unsigned char has = 0;
        if (it) {
            VT(it, 7, Get_t)(it, &has);
            while (has && seen < 10) {
                void *cur = NULL;
                VT(it, 6, Get_t)(it, &cur);      /* Current */
                if (cur) seen++;
                RELEASE(cur);
                VT(it, 8, Get_t)(it, &has);      /* MoveNext */
            }
        }
        CHECK("IIterable: two", seen == 2);
        RELEASE(it);
        RELEASE(iterable);
    } else CHECK("IIterable<IXmlNode>", FALSE);

    /* building: an element with an attribute, and more text */
    void *audio = NULL, *anode = NULL, *added = NULL, *more = NULL, *mnode = NULL;
    name = hs(L"audio");
    VT(doc, D_CREATE_ELEMENT, StrOut_t)(doc, name, &audio);
    WindowsDeleteString(name);
    CHECK("CreateElement", audio != NULL);
    if (audio) {
        HSTRING a = hs(L"silent"), v = hs(L"true");
        CHECK("SetAttribute", SUCCEEDED(VT(audio, E_SET_ATTR, StrStr_t)(audio, a, v)));
        WindowsDeleteString(a);
        WindowsDeleteString(v);
        QI(audio, &IID_IXmlNode_, &anode);
        CHECK("AppendChild", SUCCEEDED(VT(node, N_APPEND, ObjOut_t)(node, anode, &added)) && added);
        RELEASE(added);
        CHECK("GetXml has it", xml_has(doc, L"<audio silent=\"true\"/>", TRUE));
    }
    name = hs(L" and more");
    VT(doc, D_CREATE_TEXT, StrOut_t)(doc, name, &more);
    WindowsDeleteString(name);
    if (more && t1) {
        void *t1n = NULL;
        QI(more, &IID_IXmlNode_, &mnode);
        QI(t1, &IID_IXmlNode_, &t1n);
        added = NULL;
        CHECK("CreateTextNode, AppendChild", SUCCEEDED(VT(t1n, N_APPEND, ObjOut_t)(t1n, mnode, &added)));
        RELEASE(added);
        CHECK("the text joined", inner_is(t1, L"Body line and more"));
        RELEASE(t1n);
    } else CHECK("CreateTextNode", FALSE);
    if (anode) {
        void *gone = NULL;
        CHECK("RemoveChild", SUCCEEDED(VT(node, N_REMOVE, ObjOut_t)(node, anode, &gone)) && gone);
        RELEASE(gone);
        CHECK("GetXml without it", xml_has(doc, L"<audio", FALSE));
    }

    /* XPath, the attribute map */
    void *sel = NULL, *found = NULL, *attr = NULL;
    if (SUCCEEDED(QI(doc, &IID_IXmlNodeSelector_, &sel))) {
        HSTRING q = hs(L"//binding/@template");
        VT(sel, 6, StrOut_t)(sel, q, &found);   /* SelectSingleNode */
        WindowsDeleteString(q);
        type = 0;
        if (found) VT(found, N_TYPE, Get_t)(found, &type);
        CHECK("SelectSingleNode: an attribute", type == 2);
        if (found && SUCCEEDED(QI(found, &IID_IXmlAttribute_, &attr))) {
            CHECK("its Value", str_is(attr, 8, L"ToastGeneric"));
            CHECK("its Name", str_is(attr, 6, L"template"));
        } else CHECK("IXmlAttribute", FALSE);
        RELEASE(attr);
        RELEASE(found);
        void *all = NULL;
        q = hs(L"/toast/visual/binding/text");
        VT(sel, 7, StrOut_t)(sel, q, &all);     /* SelectNodes */
        WindowsDeleteString(q);
        CHECK("SelectNodes: two", all && count(all) == 2);
        RELEASE(all);
        RELEASE(sel);
    } else CHECK("IXmlNodeSelector", FALSE);
    void *map = NULL, *launch = NULL;
    VT(node, N_ATTRIBUTES, Get_t)(node, &map);
    if (map) {
        void *m = NULL;
        CHECK("Attributes is an IXmlNamedNodeMap", SUCCEEDED(QI(map, &IID_IXmlNamedNodeMap_, &m)));
        CHECK("one attribute", count(map) == 1);
        name = hs(L"launch");
        if (m) VT(m, M_GET_NAMED, StrOut_t)(m, name, &launch);
        WindowsDeleteString(name);
        CHECK("GetNamedItem", launch != NULL);
        RELEASE(launch);
        RELEASE(m);
        RELEASE(map);
    } else CHECK("Attributes", FALSE);

    /* a namespaced element */
    void *st = NULL, *uri = NULL, *nsel = NULL, *nsn = NULL;
    HSTRING pvcls = hs(L"Windows.Foundation.PropertyValue"), us = hs(L"urn:nova-test");
    if (SUCCEEDED(RoGetActivationFactory(pvcls, &IID_IPropertyValueStatics_, &st)))
        VT(st, 18, StrOut_t)(st, us, &uri);     /* CreateString */
    WindowsDeleteString(pvcls);
    WindowsDeleteString(us);
    name = hs(L"p:item");
    if (uri) VT(doc, D_CREATE_ELEMENT_NS, HRESULT (STDMETHODCALLTYPE *)(void *, void *, HSTRING, void **))(doc, uri, name, &nsel);
    WindowsDeleteString(name);
    if (nsel && SUCCEEDED(QI(nsel, &IID_IXmlNode_, &nsn))) {
        void *b = NULL;
        VT(nsn, N_NS, Get_t)(nsn, &b);
        CHECK("NamespaceUri", boxed_is(b, L"urn:nova-test"));
        RELEASE(b);
        VT(nsn, N_LOCAL, Get_t)(nsn, &b);
        CHECK("LocalName", boxed_is(b, L"item"));
        RELEASE(b);
        VT(nsn, N_PREFIX, Get_t)(nsn, &b);
        CHECK("Prefix", boxed_is(b, L"p"));
        RELEASE(b);
    } else CHECK("CreateElementNS", FALSE);
    RELEASE(nsn);
    RELEASE(nsel);
    RELEASE(uri);
    RELEASE(st);

    /* XmlLoadSettings: element content white space kept by default, dropped when asked */
    void *doc2 = activate(L"Windows.Data.Xml.Dom.XmlDocument"), *settings = activate(L"Windows.Data.Xml.Dom.XmlLoadSettings");
    void *ls = NULL;
    CHECK("XmlLoadSettings activates", settings && SUCCEEDED(QI(settings, &IID_IXmlLoadSettings_, &ls)));
    if (doc2 && ls) {
        void *d2 = NULL, *r2 = NULL, *r2n = NULL, *kids = NULL;
        QI(doc2, &IID_IXmlDocument_, &d2);
        CHECK("loads with white space", SUCCEEDED(load(d2, L"<a> <b/> </a>", NULL)));
        VT(d2, D_ELEMENT, Get_t)(d2, &r2);
        if (r2 && SUCCEEDED(QI(r2, &IID_IXmlNode_, &r2n))) VT(r2n, N_CHILDREN, Get_t)(r2n, &kids);
        CHECK("kept: three children", kids && count(kids) == 3);
        RELEASE(kids);
        RELEASE(r2n);
        RELEASE(r2);
        unsigned char ws = 9;
        VT(ls, 14, Get_t)(ls, &ws);
        CHECK("ElementContentWhiteSpace's default", ws == 1);
        VT(ls, 15, HRESULT (STDMETHODCALLTYPE *)(void *, unsigned char))(ls, 0);
        CHECK("LoadXml with settings", SUCCEEDED(load(d2, L"<a> <b/> </a>", ls)));
        VT(d2, D_ELEMENT, Get_t)(d2, &r2);
        if (r2 && SUCCEEDED(QI(r2, &IID_IXmlNode_, &r2n))) VT(r2n, N_CHILDREN, Get_t)(r2n, &kids);
        CHECK("dropped: one child", kids && count(kids) == 1);
        RELEASE(kids);
        RELEASE(r2n);
        RELEASE(r2);
        HRESULT hr = load(d2, L"<toast><visual></toast>", NULL);
        printf("  a parse error: %08lx\n", (unsigned long)hr);
        CHECK("a parse error's code (0xC00CE5xx)", ((unsigned long)hr & 0xFFFFFF00UL) == 0xC00CE500UL);
        RELEASE(d2);
    }
    RELEASE(ls);
    RELEASE(settings);
    RELEASE(doc2);

    RELEASE(more);
    RELEASE(mnode);
    RELEASE(audio);
    RELEASE(anode);
    RELEASE(tn);
    RELEASE(t0);
    RELEASE(t1);
    RELEASE(texts);
    RELEASE(node);
    RELEASE(root);
    RELEASE(doc);
    printf("wrtxmltest: %d passed, %d failed\n", pass, fail);
    return fail ? 1 : 0;
}
