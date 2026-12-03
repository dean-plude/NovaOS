/*
 * icons.c — the system image lists: small (16x16) and large (32x32) icons
 * for folders, drives and the common file types, drawn here, which
 * SHGetFileInfo(SHGFI_SYSICONINDEX) and SHGetImageList hand to programs
 * (file managers show them in their list views).
 */

#define NOVA_BUILD_SHELL32
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

enum { IC_FILE, IC_FOLDER, IC_FOLDER_OPEN, IC_EXE, IC_TEXT, IC_ARCHIVE, IC_IMAGE, IC_DLL, IC_DRIVE,
       IC_RENAME, IC_HOME, IC_CLOUD,
       IC_DESKTOP, IC_DELETE, IC_RECYCLE, IC_RECYCLE_FULL, IC_NETWORK,
       IC_VIEW_LIST, IC_VIEW_DETAILS, IC_MORE, IC_MENU, IC_DOWNLOAD, IC_PLUS,
       IC_CUT, IC_COPY, IC_PASTE, IC_SEARCH, IC_COUNT };

static HIMAGELIST g_list[2];            /* large, small */

/* ---- a tiny painter on a 16-unit grid, scaled to the icon size ---- */
typedef struct { DWORD *px; int size; } Canvas;

static void fill(Canvas *c, int x0, int y0, int x1, int y1, DWORD argb)
{
    int k = c->size / 16;
    for (int y = y0 * k; y < y1 * k && y < c->size; y++)
        for (int x = x0 * k; x < x1 * k && x < c->size; x++)
            if (x >= 0 && y >= 0) c->px[y * c->size + x] = argb;
}

static void box(Canvas *c, int x0, int y0, int x1, int y1, DWORD border, DWORD inside)
{
    int k = c->size / 16;
    fill(c, x0, y0, x1, y1, border);
    for (int y = y0 * k + 1; y < y1 * k - 1; y++)
        for (int x = x0 * k + 1; x < x1 * k - 1; x++)
            c->px[y * c->size + x] = inside;
}

static void line(Canvas *c, int x0, int y0, int x1, int y1, DWORD color)
{
    int dx = x1 >= x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = y1 >= y0 ? y0 - y1 : y1 - y0;
    int sy = y0 < y1 ? 1 : -1;
    int error = dx + dy;
    for (;;) {
        fill(c, x0, y0, x0 + 1, y0 + 1, color);
        if (x0 == x1 && y0 == y1) break;
        int twice = 2 * error;
        if (twice >= dy) { error += dy; x0 += sx; }
        if (twice <= dx) { error += dx; y0 += sy; }
    }
}

static void page(Canvas *c, DWORD tint)
{
    box(c, 3, 1, 13, 15, 0xFF8C939Bu, tint);
    box(c, 9, 1, 13, 5, 0xFF8C939Bu, 0xFFE3E7EBu);           /* the folded corner */
}

static void draw(Canvas *c, int kind)
{
    switch (kind) {
    case IC_FOLDER:
        fill(c, 1, 3, 7, 5, 0xFFD9A21Fu);
        fill(c, 1, 4, 15, 14, 0xFFD9A21Fu);
        fill(c, 1, 6, 15, 14, 0xFFFFC94Au);
        break;
    case IC_FOLDER_OPEN:
        fill(c, 1, 3, 7, 5, 0xFFD9A21Fu);
        fill(c, 1, 4, 15, 8, 0xFFD9A21Fu);
        fill(c, 2, 7, 14, 14, 0xFFFFC94Au);
        fill(c, 1, 10, 4, 15, 0xFFD9A21Fu);
        break;
    case IC_HOME:
        /* Shared Shell32 icon for the virtual Home namespace. */
        fill(c, 1, 7, 4, 9, 0xFF3F83E8u);
        fill(c, 4, 5, 7, 7, 0xFF3F83E8u);
        fill(c, 7, 3, 9, 5, 0xFF3F83E8u);
        fill(c, 9, 5, 12, 7, 0xFF3F83E8u);
        fill(c, 12, 7, 15, 9, 0xFF3F83E8u);
        fill(c, 3, 8, 13, 15, 0xFF4C8BF5u);
        fill(c, 7, 11, 9, 15, 0xFFFFFFFFu);
        break;
    case IC_CLOUD:
        /* Shared Shell32 icon for the virtual OneDrive namespace. */
        fill(c, 2, 8, 14, 13, 0xFF45A5E8u);
        fill(c, 4, 6, 8, 10, 0xFF45A5E8u);
        fill(c, 7, 4, 12, 10, 0xFF45A5E8u);
        fill(c, 11, 7, 15, 11, 0xFF45A5E8u);
        fill(c, 3, 12, 13, 14, 0xFF45A5E8u);
        break;
    case IC_DRIVE:
        box(c, 1, 5, 15, 12, 0xFF5F6368u, 0xFFBDC1C6u);
        fill(c, 2, 9, 14, 11, 0xFF9AA0A6u);
        fill(c, 12, 7, 13, 8, 0xFF34A853u);
        break;
    case IC_DESKTOP:
        box(c, 1, 2, 15, 12, 0xFF56616Bu, 0xFFB7DDF5u);
        fill(c, 3, 4, 13, 10, 0xFF4C8BF5u);
        fill(c, 7, 12, 9, 14, 0xFF56616Bu);
        fill(c, 4, 14, 12, 15, 0xFF56616Bu);
        break;
    case IC_DELETE:
        fill(c, 4, 3, 12, 5, 0xFF5F6368u);
        fill(c, 6, 1, 10, 3, 0xFF5F6368u);
        box(c, 4, 5, 12, 15, 0xFF5F6368u, 0xFFD8DDE2u);
        fill(c, 6, 7, 7, 13, 0xFF9299A0u);
        fill(c, 9, 7, 10, 13, 0xFF9299A0u);
        break;
    case IC_RENAME:
        for (int step = 0; step < 8; ++step)
            fill(c, 4 + step, 11 - step, 6 + step, 12 - step, 0xFF4C8BF5u);
        fill(c, 2, 12, 6, 14, 0xFF5F6368u);
        fill(c, 3, 11, 5, 12, 0xFF5F6368u);
        fill(c, 10, 3, 12, 5, 0xFFB7DDF5u);
        break;
    case IC_RECYCLE:
    case IC_RECYCLE_FULL:
        box(c, 3, 4, 13, 15, 0xFF78838Cu,
            kind == IC_RECYCLE ? 0xFFE6EAEDu : 0xFFBCDDF5u);
        fill(c, 2, 3, 14, 5, 0xFF66727Cu);
        fill(c, 6, 1, 10, 3, 0xFF66727Cu);
        fill(c, 5, 7, 6, 12, 0xFF9AA0A6u);
        fill(c, 8, 7, 9, 12, 0xFF9AA0A6u);
        if (kind == IC_RECYCLE_FULL) {
            fill(c, 4, 9, 6, 11, 0xFF4C8BF5u);
            fill(c, 9, 6, 11, 8, 0xFF4C8BF5u);
        }
        break;
    case IC_NETWORK:
        box(c, 1, 1, 15, 15, 0xFF2878B8u, 0xFFBFE3FFu);
        fill(c, 2, 7, 14, 9, 0xFF4C8BF5u);
        fill(c, 7, 2, 9, 14, 0xFF4C8BF5u);
        fill(c, 3, 4, 13, 5, 0xFF4C8BF5u);
        fill(c, 3, 11, 13, 12, 0xFF4C8BF5u);
        break;
    case IC_VIEW_LIST: {
        /* Compact list rows, matching the first Explorer footer view glyph. */
        const DWORD ink = 0xFF303236u;
        fill(c, 2, 3, 14, 5, ink);
        fill(c, 2, 7, 14, 9, ink);
        fill(c, 2, 11, 14, 13, ink);
        break;
    }
    case IC_VIEW_DETAILS: {
        /* Three aligned name/detail rows, matching the selected footer glyph. */
        const DWORD ink = 0xFF303236u;
        fill(c, 2, 3, 4, 5, ink);
        fill(c, 6, 3, 14, 5, ink);
        fill(c, 2, 7, 4, 9, ink);
        fill(c, 6, 7, 14, 9, ink);
        fill(c, 2, 11, 4, 13, ink);
        fill(c, 6, 11, 14, 13, ink);
        break;
    }
    case IC_MORE: {
        /* Three evenly spaced dots for the Explorer overflow command. */
        const DWORD ink = 0xFF303236u;
        fill(c, 2, 7, 4, 9, ink);
        fill(c, 7, 7, 9, 9, ink);
        fill(c, 12, 7, 14, 9, ink);
        break;
    }
    case IC_MENU: {
        /* Four thin rows matching the Details command glyph in Explorer. */
        const DWORD ink = 0xFF303236u;
        fill(c, 2, 2, 13, 3, ink);
        fill(c, 2, 5, 13, 6, ink);
        fill(c, 2, 9, 13, 10, ink);
        fill(c, 2, 12, 13, 13, ink);
        break;
    }
    case IC_DOWNLOAD: {
        const DWORD blue = 0xFF4C8BF5u;
        fill(c, 7, 2, 9, 9, blue);
        fill(c, 4, 7, 7, 10, blue);
        fill(c, 9, 7, 12, 10, blue);
        fill(c, 6, 9, 10, 11, blue);
        fill(c, 2, 12, 14, 14, blue);
        break;
    }
    case IC_PLUS: {
        const DWORD ink = 0xFF303236u;
        fill(c, 7, 2, 9, 14, ink);
        fill(c, 2, 7, 14, 9, ink);
        break;
    }
    case IC_CUT: {
        const DWORD ink = 0xFF747C84u, blue = 0xFF4C8BF5u;
        /* Scissor blades and two simple ring handles. */
        line(c, 5, 5, 13, 2, ink);
        line(c, 5, 10, 13, 14, ink);
        line(c, 7, 7, 13, 11, blue);
        line(c, 7, 9, 13, 5, blue);
        box(c, 1, 2, 6, 7, ink, 0xFFFFFFFFu);
        box(c, 1, 9, 6, 14, ink, 0xFFFFFFFFu);
        break;
    }
    case IC_COPY: {
        const DWORD edge = 0xFF7B838Bu, paper = 0xFFFFFFFFu, blue = 0xFF4C8BF5u;
        box(c, 1, 2, 11, 13, edge, 0xFFE6EAEDu);
        box(c, 4, 4, 14, 15, edge, paper);
        fill(c, 6, 7, 12, 8, blue);
        fill(c, 6, 9, 12, 10, blue);
        fill(c, 6, 11, 10, 12, blue);
        break;
    }
    case IC_PASTE: {
        const DWORD edge = 0xFF747C84u, paper = 0xFFFFFFFFu, blue = 0xFF4C8BF5u;
        box(c, 2, 3, 14, 15, edge, paper);
        fill(c, 5, 1, 11, 4, edge);
        fill(c, 6, 2, 10, 4, 0xFFE6EAEDu);
        fill(c, 4, 6, 12, 7, blue);
        fill(c, 4, 9, 12, 10, blue);
        fill(c, 4, 12, 10, 13, blue);
        break;
    }
    case IC_SEARCH: {
        const DWORD ink = 0xFF25292Du, glass = 0xFF4C8BF5u;
        /* Open square-round magnifier with a short diagonal handle. */
        fill(c, 2, 2, 9, 3, ink);
        fill(c, 1, 3, 3, 9, ink);
        fill(c, 8, 3, 10, 8, ink);
        fill(c, 3, 8, 8, 10, ink);
        fill(c, 3, 3, 8, 8, 0xFFFFFFFFu);
        line(c, 8, 8, 14, 14, glass);
        line(c, 9, 8, 14, 13, ink);
        break;
    }
    case IC_EXE:
        box(c, 1, 2, 15, 14, 0xFF2B6CD4u, 0xFFFFFFFFu);
        fill(c, 1, 2, 15, 5, 0xFF2B6CD4u);
        fill(c, 3, 7, 9, 8, 0xFF9AA0A6u);
        fill(c, 3, 9, 12, 10, 0xFF9AA0A6u);
        fill(c, 3, 11, 7, 12, 0xFF9AA0A6u);
        break;
    case IC_TEXT:
        page(c, 0xFFFFFFFFu);
        for (int y = 6; y <= 12; y += 2) fill(c, 5, y, y == 12 ? 9 : 11, y + 1, 0xFF4C8BF5u);
        break;
    case IC_ARCHIVE:
        page(c, 0xFFFFF4D6u);
        fill(c, 7, 2, 9, 14, 0xFF6B5B3Eu);
        for (int y = 3; y < 13; y += 2) fill(c, 7, y, 8, y + 1, 0xFFE0C27Au);
        fill(c, 6, 11, 10, 14, 0xFF6B5B3Eu);
        break;
    case IC_IMAGE:
        box(c, 1, 3, 15, 13, 0xFF8C939Bu, 0xFFBFE3FFu);
        fill(c, 2, 9, 14, 12, 0xFF5CB85Cu);
        fill(c, 10, 5, 12, 7, 0xFFFFC107u);
        break;
    case IC_DLL:
        page(c, 0xFFFFFFFFu);
        box(c, 5, 7, 11, 13, 0xFF6A4FB6u, 0xFFD9CCF5u);
        break;
    default:
        page(c, 0xFFFFFFFFu);
        break;
    }
}

static HIMAGELIST build(int size)
{
    HIMAGELIST il = ImageList_Create(size, size, ILC_COLOR32 | ILC_MASK, IC_COUNT, 8);
    if (!il) return NULL;
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size * IC_COUNT;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void *bits = NULL;
    HBITMAP bm = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bm || !bits) { ImageList_Destroy(il); return NULL; }
    DWORD *strip = bits;
    DWORD *one = LocalAlloc(LMEM_ZEROINIT, (SIZE_T)size * size * 4);
    for (int k = 0; one && k < IC_COUNT; k++) {
        ZeroMemory(one, (SIZE_T)size * size * 4);
        Canvas c = { one, size };
        draw(&c, k);
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++) strip[y * size * IC_COUNT + k * size + x] = one[y * size + x];
    }
    if (one) LocalFree(one);
    ImageList_Add(il, bm, NULL);
    DeleteObject(bm);
    return il;
}

HIMAGELIST sys_image_list(int small)
{
    int k = small ? 1 : 0;
    if (!g_list[k]) {
        HIMAGELIST l = build(small ? 16 : 32);
        if (l && InterlockedCompareExchangePointer((PVOID *)&g_list[k], l, NULL)) ImageList_Destroy(l);
    }
    return g_list[k];
}

static int ends_with_i(const WCHAR *s, const WCHAR *ext)
{
    int n = 0, m = 0;
    while (s[n]) n++;
    while (ext[m]) m++;
    if (m > n) return 0;
    for (int i = 0; i < m; i++) {
        WCHAR a = s[n - m + i], b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (WCHAR)(a + 32);
        if (a != b) return 0;
    }
    return 1;
}

int sys_virtual_icon_index(const WCHAR *path);

int sys_icon_index(const WCHAR *path, DWORD attrs)
{
    int virtual_index = sys_virtual_icon_index(path);
    if (virtual_index >= 0) return virtual_index;
    if (path && path[0] && path[1] == ':' && (!path[2] || ((path[2] == '\\' || path[2] == '/') && !path[3]))) return IC_DRIVE;
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) return IC_FOLDER;
    if (!path) return IC_FILE;
    static const WCHAR *const exe[] = { L".exe", L".com", L".bat", L".cmd", L".msi", L".scr" };
    static const WCHAR *const text[] = { L".txt", L".log", L".ini", L".md", L".c", L".h", L".cpp", L".hpp", L".py", L".js",
                                         L".json", L".xml", L".html", L".htm", L".css", L".cfg", L".csv", L".rtf" };
    static const WCHAR *const arc[] = { L".7z", L".zip", L".rar", L".tar", L".gz", L".tgz", L".xz", L".txz", L".bz2", L".tbz2",
                                        L".cab", L".iso", L".wim", L".arj", L".lzma", L".zst", L".lz", L".z", L".cpio", L".rpm",
                                        L".deb", L".dmg", L".vhd", L".vhdx", L".chm", L".001" };
    static const WCHAR *const img[] = { L".png", L".jpg", L".jpeg", L".gif", L".bmp", L".ico", L".webp", L".tif", L".tiff" };
    static const WCHAR *const dll[] = { L".dll", L".sys", L".ocx", L".drv", L".cpl" };
    for (unsigned i = 0; i < sizeof exe / sizeof *exe; i++) if (ends_with_i(path, exe[i])) return IC_EXE;
    for (unsigned i = 0; i < sizeof text / sizeof *text; i++) if (ends_with_i(path, text[i])) return IC_TEXT;
    for (unsigned i = 0; i < sizeof arc / sizeof *arc; i++) if (ends_with_i(path, arc[i])) return IC_ARCHIVE;
    for (unsigned i = 0; i < sizeof img / sizeof *img; i++) if (ends_with_i(path, img[i])) return IC_IMAGE;
    for (unsigned i = 0; i < sizeof dll / sizeof *dll; i++) if (ends_with_i(path, dll[i])) return IC_DLL;
    return IC_FILE;
}

int sys_virtual_icon_index(const WCHAR *path)
{
    static const WCHAR home[] = L"::{HOME}";
    static const WCHAR onedrive[] = L"::{ONEDRIVE}";
    if (!path) return -1;
    const WCHAR *names[] = {home, onedrive};
    const int indexes[] = {IC_HOME, IC_CLOUD};
    for (unsigned n = 0; n < ARRAYSIZE(names); ++n) {
        unsigned i = 0;
        while (path[i] && names[n][i]) {
            WCHAR a = path[i], b = names[n][i];
            if (a >= L'a' && a <= L'z') a = (WCHAR)(a - (L'a' - L'A'));
            if (b >= L'a' && b <= L'z') b = (WCHAR)(b - (L'a' - L'A'));
            if (a != b) break;
            ++i;
        }
        if (!path[i] && !names[n][i]) return indexes[n];
    }
    return -1;
}

LPCWSTR sys_virtual_namespace_name(const WCHAR *path)
{
    int index = sys_virtual_icon_index(path);
    if (index == IC_HOME) return L"Home";
    if (index == IC_CLOUD) return L"OneDrive";
    return NULL;
}

int sys_stock_icon_index(SHSTOCKICONID id)
{
    switch (id) {
    case SIID_DOCNOASSOC:
    case SIID_DOCASSOC: return IC_FILE;
    case SIID_APPLICATION: return IC_EXE;
    case SIID_FOLDER:
        return IC_FOLDER;
    case SIID_FOLDEROPEN: return IC_FOLDER_OPEN;
    case SIID_DRIVEFIXED: return IC_DRIVE;
    case SIID_WORLD:
    case SIID_MYNETWORK: return IC_NETWORK;
    case SIID_RECYCLER: return IC_RECYCLE;
    case SIID_RECYCLERFULL: return IC_RECYCLE_FULL;
    case SIID_RENAME: return IC_RENAME;
    case SIID_DELETE: return IC_DELETE;
    case SIID_DESKTOPPC: return IC_DESKTOP;
    case SIID_NOVA_VIEW_LIST: return IC_VIEW_LIST;
    case SIID_NOVA_VIEW_DETAILS: return IC_VIEW_DETAILS;
    case SIID_NOVA_MORE: return IC_MORE;
    case SIID_NOVA_MENU: return IC_MENU;
    case SIID_NOVA_DOWNLOAD: return IC_DOWNLOAD;
    case SIID_NOVA_DOCUMENT: return IC_TEXT;
    case SIID_NOVA_PICTURE: return IC_IMAGE;
    case SIID_NOVA_PLUS: return IC_PLUS;
    case SIID_NOVA_CUT: return IC_CUT;
    case SIID_NOVA_COPY: return IC_COPY;
    case SIID_NOVA_PASTE: return IC_PASTE;
    case SIID_NOVA_SEARCH: return IC_SEARCH;
    default: return -1;
    }
}

/* SHGetImageList: the list is its own IImageList (comctl32 gives it the
 * vtable), handed out with a reference of the caller's, as on Windows:
 * .NET programs (ShareX's file icons) call it through COM and release it */
SHSTDAPI_(HRESULT) SHGetImageList(int which, REFIID riid, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    /* SHIL_* values are 0..4 (large, small, extra-large, system-small,
     * jumbo).  Reject unknown selectors instead of silently returning the
     * large list, which makes callers believe they got the requested list. */
    if (which < 0 || which > 4) return E_INVALIDARG;
    HIMAGELIST l = sys_image_list(which == 1 /* SHIL_SMALL */ || which == 3 /* SHIL_SYSSMALL */);
    return l ? HIMAGELIST_QueryInterface(l, riid, out) : E_FAIL;
}

SHSTDAPI_(BOOL) Shell_GetImageLists(HIMAGELIST *large, HIMAGELIST *small)
{
    if (large) *large = sys_image_list(0);
    if (small) *small = sys_image_list(1);
    return TRUE;
}

SHSTDAPI_(int) Shell_GetCachedImageIndexW(LPCWSTR path, int index, UINT flags)
{
    (void)index; (void)flags;
    return sys_icon_index(path, GetFileAttributesW(path));
}
