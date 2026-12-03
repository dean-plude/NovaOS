/* Standard MSStyles backgrounds and image glyphs on GDI destinations. */
#include "theme_draw.h"

#define IMAGE_BYTES (16u * 1024u * 1024u)
#define CACHE_BYTES (32u * 1024u * 1024u)
#define BITMAP_PAGE 4096u
#define IMAGE_LIMIT 4096
#define DRAW_LIMIT 32768
#define DRAW_PIXELS (64u * 1024u * 1024u)
#define NOT_FOUND HRESULT_FROM_WIN32(1168)
#define COLOR_KEY_NONE ((DWORD)0xffffffffu)

static void *png_alloc(size_t bytes)
{
    return bytes <= IMAGE_BYTES ? HeapAlloc(GetProcessHeap(), 0, bytes) : NULL;
}

static void *png_realloc(void *ptr, size_t bytes)
{
    if (!ptr) return png_alloc(bytes);
    return bytes <= IMAGE_BYTES ? HeapReAlloc(GetProcessHeap(), 0, ptr, bytes) : NULL;
}

static void png_free(void *ptr)
{
    if (ptr) HeapFree(GetProcessHeap(), 0, ptr);
}

#define STBI_MALLOC(n) png_alloc(n)
#define STBI_REALLOC(p, n) png_realloc(p, n)
#define STBI_FREE(p) png_free(p)
#define STBI_ASSERT(x) ((void)0)
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS IMAGE_LIMIT
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#include "../../third_party/stb/stb_image.h"
#pragma clang diagnostic pop

/* IDs from the Visual Styles schema. TMT_DISKSTREAM is both a primitive and
 * the property carrying the atlas resource in modern DWM styles. */
enum {
    TMT_ENUM = 200, TMT_INT = 202, TMT_BOOL = 203, TMT_COLOR = 204,
    TMT_MARGINS = 205, TMT_FILENAME = 206, TMT_POSITION = 208,
    TMT_RECT = 209, TMT_DISKSTREAM = 213,
    TMT_TRANSPARENT = 2201, TMT_BORDERONLY = 2203, TMT_BGFILL = 2205,
    TMT_GLYPHTRANSPARENT = 2206, TMT_GLYPHONLY = 2207, TMT_MIRRORIMAGE = 2209,
    TMT_UNIFORMSIZING = 2210, TMT_IMAGECOUNT = 2401, TMT_BORDERSIZE = 2403,
    TMT_ROUNDCORNERWIDTH = 2404, TMT_ROUNDCORNERHEIGHT = 2405,
    TMT_GRADIENTRATIO1 = 2406, TMT_TRUESIZESTRETCHMARK = 2419,
    TMT_IMAGEFILE = 3001, TMT_GLYPHIMAGEFILE = 3008, TMT_MINSIZE = 3403,
    TMT_SIZINGMARGINS = 3601, TMT_BORDERCOLOR = 3801, TMT_FILLCOLOR = 3802,
    TMT_TRANSPARENTCOLOR = 3809, TMT_GRADIENTCOLOR1 = 3810,
    TMT_GLYPHTRANSPARENTCOLOR = 3820, TMT_BGTYPE = 4001, TMT_BORDERTYPE = 4002,
    TMT_FILLTYPE = 4003, TMT_SIZINGTYPE = 4004, TMT_HALIGN = 4005, TMT_VALIGN = 4007,
    TMT_IMAGELAYOUT = 4011, TMT_GLYPHTYPE = 4012, TMT_IMAGESELECTTYPE = 4013,
    TMT_TRUESIZESCALINGTYPE = 4015, TMT_ATLASIMAGE = 8000, TMT_ATLASRECT = 8002,
};
enum { BG_IMAGEFILE, BG_BORDERFILL, BG_NONE };
enum { SIZING_TRUE, SIZING_STRETCH, SIZING_TILE };
enum { SELECT_NONE, SELECT_SIZE, SELECT_DPI };
enum { GLYPH_NONE, GLYPH_IMAGE };
enum { BORDER_RECT, BORDER_ROUNDRECT, BORDER_ELLIPSE };
enum { FILL_SOLID, FILL_VERTGRADIENT, FILL_HORZGRADIENT };
enum { ALIGN_START, ALIGN_CENTER, ALIGN_END };
#define DTBG_VALID (DTBG_CLIPRECT | DTBG_DRAWSOLID | DTBG_OMITBORDER | DTBG_OMITCONTENT | \
                    DTBG_COMPUTINGREGION | DTBG_MIRRORDC | DTBG_NOMIRROR)

typedef struct Image {
    struct Image *next;
    const uint8_t *resource;
    DWORD key;
    BOOL solid, mirror, transparent;
    HBITMAP bitmap;
    const DWORD *pixels;
    int width, height;
    size_t bytes;
} Image;

struct MsThemeDrawCache {
    SRWLOCK lock;
    Image *images;
    size_t bytes;
};

typedef struct {
    MsThemeDrawCache *cache;
    const MsTheme *theme;
    int cls, part, state;
    UINT dpi;
} ThemePart;

typedef struct {
    Image *image;
    RECT source;
    int dpi;
} Sprite;

typedef struct {
    uint32_t id;
    int dpi;
} ImageChoice;

static int width(const RECT *r) { return r->right - r->left; }
static int height(const RECT *r) { return r->bottom - r->top; }
static int lower(int a, int b) { return a < b ? a : b; }
static int higher(int a, int b) { return a > b ? a : b; }

static BOOL bounded_rect(const RECT *r)
{
    return !r || (r->left >= -DRAW_LIMIT && r->top >= -DRAW_LIMIT &&
                  r->right <= DRAW_LIMIT && r->bottom <= DRAW_LIMIT &&
                  r->right >= r->left && r->bottom >= r->top &&
                  width(r) <= DRAW_LIMIT && height(r) <= DRAW_LIMIT &&
                  (uint32_t)width(r) * (uint32_t)height(r) <= DRAW_PIXELS);
}

static int scaled(int n, int dpi, int base)
{
    return (n * dpi + base / 2) / base;
}

static BOOL property(const ThemePart *part, int id, int type, MsProperty *p)
{
    return MsThemeResolve(part->theme, part->cls, part->part, part->state, id, p, NULL) &&
           p->type == (uint32_t)type;
}

static BOOL scalar(const ThemePart *part, int id, int type, int *out)
{
    MsProperty p;
    if (!property(part, id, type, &p) || !p.data || p.size < 4) return FALSE;
    *out = MsThemeReadI32(p.data);
    return TRUE;
}

static int value(const ThemePart *part, int id, int type, int fallback)
{
    int result;
    return scalar(part, id, type, &result) ? result : fallback;
}

static BOOL dimensions(const ThemePart *part, int id, SIZE *size)
{
    MsProperty p;
    if (!property(part, id, TMT_POSITION, &p) || !p.data || p.size < 8) return FALSE;
    size->cx = MsThemeReadI32(p.data);
    size->cy = MsThemeReadI32(p.data + 4);
    return size->cx >= 0 && size->cx <= DRAW_LIMIT && size->cy >= 0 && size->cy <= DRAW_LIMIT;
}

static uint32_t resource_id(const ThemePart *part, int id, int type)
{
    MsProperty p;
    return property(part, id, type, &p) ? p.resource_id : 0;
}

static void delete_image(Image *image)
{
    DeleteObject(image->bitmap);
    HeapFree(GetProcessHeap(), 0, image);
}

static void clear_cache(MsThemeDrawCache *cache)
{
    while (cache->images) {
        Image *image = cache->images;
        cache->images = image->next;
        delete_image(image);
    }
}

MsThemeDrawCache *MsThemeDrawCreate(void)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(MsThemeDrawCache));
}

void MsThemeDrawDestroy(MsThemeDrawCache *cache)
{
    if (!cache) return;
    clear_cache(cache);
    HeapFree(GetProcessHeap(), 0, cache);
}

static HRESULT decode_image(const MsResource *resource, DWORD key, BOOL solid, BOOL mirror, Image **out)
{
    int w, h, components;
    if (!resource->size || resource->size > IMAGE_BYTES ||
        !stbi_info_from_memory(resource->data, (int)resource->size, &w, &h, &components) ||
        w <= 0 || w > IMAGE_LIMIT || h <= 0 || h > IMAGE_LIMIT ||
        (size_t)w * h > IMAGE_BYTES / 4) return E_FAIL;
    stbi_uc *rgba = stbi_load_from_memory(resource->data, (int)resource->size, &w, &h, &components, 4);
    if (!rgba) return E_FAIL;

    Image *image = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*image));
    if (!image) {
        stbi_image_free(rgba);
        return E_OUTOFMEMORY;
    }
    BITMAPINFO info = { .bmiHeader = {
        .biSize = sizeof(BITMAPINFOHEADER), .biWidth = w, .biHeight = -h,
        .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB,
    } };
    DWORD *pixels = NULL;
    image->bitmap = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)&pixels, NULL, 0);
    if (!image->bitmap || !pixels) {
        stbi_image_free(rgba);
        delete_image(image);
        return E_OUTOFMEMORY;
    }
    image->resource = resource->data;
    image->key = key;
    image->solid = solid;
    image->mirror = mirror;
    image->pixels = pixels;
    image->width = w;
    image->height = h;
    /* CreateDIBSection commits pages even for a tiny icon. */
    image->bytes = ((size_t)w * h * 4 + BITMAP_PAGE - 1) & ~(size_t)(BITMAP_PAGE - 1);
    BOOL use_key = !solid && key != COLOR_KEY_NONE && (components & 1);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const BYTE *p = rgba + ((size_t)y * w + x) * 4;
            unsigned a = solid ? 255 : (use_key && RGB(p[0], p[1], p[2]) == key ? 0 : p[3]);
            unsigned r = (p[0] * a + 127) / 255, g = (p[1] * a + 127) / 255, b = (p[2] * a + 127) / 255;
            pixels[(size_t)y * w + (mirror ? w - 1 - x : x)] = a << 24 | r << 16 | g << 8 | b;
            image->transparent |= a != 255;
        }
    }
    stbi_image_free(rgba);
    *out = image;
    return S_OK;
}

static HRESULT cached_image(MsThemeDrawCache *cache, const MsResource *resource,
                            DWORD key, BOOL solid, BOOL mirror, Image **out)
{
    Image **candidate = &cache->images;
    while (*candidate) {
        Image *image = *candidate;
        if (image->resource == resource->data && image->key == key &&
            image->solid == solid && image->mirror == mirror) {
            *candidate = image->next;
            image->next = cache->images;
            cache->images = image;
            *out = image;
            return S_OK;
        }
        candidate = &image->next;
    }
    Image *image;
    HRESULT hr = decode_image(resource, key, solid, mirror, &image);
    if (FAILED(hr)) return hr;
    while (cache->bytes + image->bytes > CACHE_BYTES) {
        Image **last = &cache->images;
        while ((*last)->next) last = &(*last)->next;
        cache->bytes -= (*last)->bytes;
        delete_image(*last);
        *last = NULL;
    }
    image->next = cache->images;
    cache->images = image;
    cache->bytes += image->bytes;
    *out = image;
    return S_OK;
}

static BOOL image_dimensions(const ThemePart *part, uint32_t id, SIZE *size)
{
    MsResource resource;
    int w, h, components;
    if (!MsThemeResource(part->theme, "IMAGE", id, &resource) || resource.size > IMAGE_BYTES ||
        !stbi_info_from_memory(resource.data, (int)resource.size, &w, &h, &components) ||
        w <= 0 || w > IMAGE_LIMIT || h <= 0 || h > IMAGE_LIMIT) return FALSE;
    int count = higher(1, value(part, TMT_IMAGECOUNT, TMT_INT, 1));
    if (value(part, TMT_IMAGELAYOUT, TMT_ENUM, 0) == 1) w /= count;
    else h /= count;
    *size = (SIZE){w, h};
    return w > 0 && h > 0;
}

static ImageChoice choose_image(const ThemePart *part, const RECT *bounds, BOOL glyph)
{
    static const int images[] = {3002, 3003, 3004, 3005, 3006, 3009, 3010};
    static const int min_dpi[] = {2420, 2421, 2422, 2423, 2424, 2433, 2434};
    static const int min_size[] = {3404, 3405, 3406, 3407, 3408, 3410, 3411};
    ImageChoice base = {resource_id(part, glyph ? TMT_GLYPHIMAGEFILE : TMT_IMAGEFILE, TMT_FILENAME), 96};
    int glyph_type = value(part, TMT_GLYPHTYPE, TMT_ENUM, GLYPH_NONE);
    if (glyph && base.id) return base;
    /* A number of Windows styles keep the button plate in IMAGEFILE and put
     * its DPI glyphs in IMAGEFILE1..7. Do not select one of those glyphs as
     * the plate when the part declares a separate image glyph. */
    if (!glyph && base.id && glyph_type == GLYPH_IMAGE &&
        !resource_id(part, TMT_GLYPHIMAGEFILE, TMT_FILENAME)) return base;
    int selection = value(part, TMT_IMAGESELECTTYPE, TMT_ENUM, SELECT_NONE);
    ImageChoice selected = {0, 96}, first = {0, 96};
    int64_t selected_area = -1;
    for (unsigned i = 0; i < ARRAYSIZE(images); ++i) {
        uint32_t id = resource_id(part, images[i], TMT_FILENAME);
        if (!id) continue;
        int dpi = value(part, min_dpi[i], TMT_INT, 0);
        ImageChoice current = {id, dpi > 0 && dpi <= DRAW_LIMIT ? dpi : 96};
        if (!first.id) first = current;
        if (selection == SELECT_DPI && dpi > 0 && dpi <= (int)part->dpi) selected = current;
        if (selection == SELECT_SIZE && bounds) {
            SIZE minimum;
            BOOL have_minimum = dimensions(part, min_size[i], &minimum);
            if (have_minimum) {
                minimum.cx = scaled(minimum.cx, part->dpi, 96);
                minimum.cy = scaled(minimum.cy, part->dpi, 96);
            } else if (image_dimensions(part, id, &minimum)) {
                minimum.cx = scaled(minimum.cx, part->dpi, current.dpi);
                minimum.cy = scaled(minimum.cy, part->dpi, current.dpi);
                have_minimum = TRUE;
            }
            if (have_minimum && width(bounds) >= minimum.cx && height(bounds) >= minimum.cy) {
                int64_t area = (int64_t)minimum.cx * minimum.cy;
                if (area > selected_area) {
                    selected = current;
                    selected_area = area;
                }
            }
        }
    }
    if (selected.id) return selected;
    if (first.id && (selection == SELECT_SIZE || selection == SELECT_DPI)) return first;
    return base.id || glyph ? base : first;
}

static BOOL atlas_rect(const ThemePart *part, RECT *rect)
{
    MsProperty p;
    if (!property(part, TMT_ATLASRECT, TMT_RECT, &p) || !p.data || p.size < 16) return FALSE;
    *rect = (RECT){ MsThemeReadI32(p.data), MsThemeReadI32(p.data + 4),
                    MsThemeReadI32(p.data + 8), MsThemeReadI32(p.data + 12) };
    return TRUE;
}

static HRESULT load_sprite(const ThemePart *part, const RECT *bounds, BOOL glyph,
                            DWORD options, Sprite *sprite)
{
    ImageChoice choice = choose_image(part, bounds, glyph);
    RECT rect;
    BOOL atlas = !glyph && !choice.id && atlas_rect(part, &rect);
    if (atlas) {
        choice.id = resource_id(part, TMT_ATLASIMAGE, TMT_DISKSTREAM);
        if (!choice.id) choice.id = resource_id(part, TMT_DISKSTREAM, TMT_DISKSTREAM);
    }
    MsResource resource;
    if (!choice.id || !MsThemeResource(part->theme, atlas ? "STREAM" : "IMAGE", choice.id, &resource))
        return NOT_FOUND;
    int color;
    DWORD key = COLOR_KEY_NONE;
    if (value(part, glyph ? TMT_GLYPHTRANSPARENT : TMT_TRANSPARENT, TMT_BOOL, FALSE) &&
        scalar(part, glyph ? TMT_GLYPHTRANSPARENTCOLOR : TMT_TRANSPARENTCOLOR, TMT_COLOR, &color))
        key = (DWORD)color & 0x00ffffff;
    BOOL mirror = (options & DTBG_MIRRORDC) && !(options & DTBG_NOMIRROR) &&
                  value(part, TMT_MIRRORIMAGE, TMT_BOOL, TRUE);
    Image *image;
    HRESULT hr = cached_image(part->cache, &resource, key, !!(options & DTBG_DRAWSOLID), mirror, &image);
    if (FAILED(hr)) return hr;
    if (!atlas) rect = (RECT){0, 0, image->width, image->height};
    if (rect.left < 0 || rect.top < 0 || rect.right > image->width || rect.bottom > image->height ||
        rect.right <= rect.left || rect.bottom <= rect.top) return E_FAIL;
    int count = value(part, TMT_IMAGECOUNT, TMT_INT, 1);
    int layout = value(part, TMT_IMAGELAYOUT, TMT_ENUM, 0);
    int axis = layout == 1 ? width(&rect) : height(&rect);
    if (count < 1 || (layout != 0 && layout != 1) || axis < count) return E_FAIL;
    /* A strip can end with padding after its equal-sized state frames. */
    int index = lower(higher(part->state, 1), count) - 1;
    int frame = axis / count;
    if (layout == 1) {
        rect.left += index * frame;
        rect.right = rect.left + frame;
    } else {
        rect.top += index * frame;
        rect.bottom = rect.top + frame;
    }
    if (mirror) {
        int left = image->width - rect.right;
        rect.right = image->width - rect.left;
        rect.left = left;
    }
    *sprite = (Sprite){image, rect, choice.dpi};
    return S_OK;
}

static void fit_edges(int total, int *start, int *end)
{
    int sum = *start + *end;
    if (sum <= total) return;
    *start = total * *start / sum;
    *end = total - *start;
}

static SIZE desired_size(const ThemePart *part, const Sprite *sprite, int sizing, const RECT *bounds)
{
    SIZE result = {width(&sprite->source), height(&sprite->source)};
    if (sizing == SIZING_TRUE) {
        int mark = lower(higher(value(part, TMT_TRUESIZESTRETCHMARK, TMT_INT, 0), 0), 10000);
        int scaling = value(part, TMT_TRUESIZESCALINGTYPE, TMT_ENUM, SELECT_NONE);
        if (scaling == SELECT_DPI && (int)part->dpi * 100 >= sprite->dpi * (100 + mark)) {
            result.cx = higher(1, lower(DRAW_LIMIT, scaled(result.cx, part->dpi, sprite->dpi)));
            result.cy = higher(1, lower(DRAW_LIMIT, scaled(result.cy, part->dpi, sprite->dpi)));
        }
        if (bounds) {
            int w = width(bounds), h = height(bounds);
            if (scaling == SELECT_SIZE && (int64_t)w * 100 >= (int64_t)result.cx * (100 + mark) &&
                (int64_t)h * 100 >= (int64_t)result.cy * (100 + mark)) return (SIZE){w, h};
            result.cx = lower(result.cx, w);
            result.cy = lower(result.cy, h);
        }
    } else if (bounds) {
        int w = width(bounds), h = height(bounds);
        /* In a split image, IMAGEFILE is a stretchable plate. Its strip
         * can be only a few pixels wide. Apply uniform sizing to the glyph
         * instead of preserving the aspect ratio of that strip. */
        BOOL split_image = sizing == SIZING_STRETCH &&
            value(part, TMT_GLYPHTYPE, TMT_ENUM, GLYPH_NONE) == GLYPH_IMAGE &&
            resource_id(part, TMT_IMAGEFILE, TMT_FILENAME) &&
            !resource_id(part, TMT_GLYPHIMAGEFILE, TMT_FILENAME);
        if (!split_image && value(part, TMT_UNIFORMSIZING, TMT_BOOL, FALSE)) {
            if (w * result.cy < h * result.cx) h = scaled(result.cy, w, result.cx);
            else w = scaled(result.cx, h, result.cy);
        }
        return (SIZE){w, h};
    }
    return result;
}

static RECT aligned_rect(const ThemePart *part, const RECT *bounds, SIZE size)
{
    int horizontal = value(part, TMT_HALIGN, TMT_ENUM, ALIGN_CENTER);
    int vertical = value(part, TMT_VALIGN, TMT_ENUM, ALIGN_CENTER);
    int x = bounds->left, y = bounds->top;
    if (horizontal == ALIGN_CENTER) x += (width(bounds) - size.cx) / 2;
    else if (horizontal == ALIGN_END) x += width(bounds) - size.cx;
    if (vertical == ALIGN_CENTER) y += (height(bounds) - size.cy) / 2;
    else if (vertical == ALIGN_END) y += height(bounds) - size.cy;
    return (RECT){x, y, x + size.cx, y + size.cy};
}

static BOOL blit(HDC dc, HDC source, const RECT *dst, const RECT *src, BOOL transparent)
{
    if (transparent) {
        BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        return AlphaBlend(dc, dst->left, dst->top, width(dst), height(dst), source,
                          src->left, src->top, width(src), height(src), blend);
    }
    return StretchBlt(dc, dst->left, dst->top, width(dst), height(dst), source,
                      src->left, src->top, width(src), height(src), SRCCOPY);
}

static BOOL paint_patch(HDC dc, HDC source, const RECT *clip, const RECT *dst, const RECT *src,
                        BOOL transparent, int tile_w, int tile_h)
{
    int left = higher(dst->left, clip->left), top = higher(dst->top, clip->top);
    int right = lower(dst->right, clip->right), bottom = lower(dst->bottom, clip->bottom);
    if (left >= right || top >= bottom || width(src) <= 0 || height(src) <= 0) return TRUE;
    if (!tile_w && !tile_h) return blit(dc, source, dst, src, transparent);
    int step_x = tile_w ? tile_w : width(dst), step_y = tile_h ? tile_h : height(dst);
    int start_x = dst->left + (left - dst->left) / step_x * step_x;
    int start_y = dst->top + (top - dst->top) / step_y * step_y;
    for (int y = start_y; y < bottom; y += step_y) {
        for (int x = start_x; x < right; x += step_x) {
            RECT tile = {x, y, lower(x + step_x, dst->right), lower(y + step_y, dst->bottom)};
            RECT cell = *src;
            cell.right = cell.left + higher(1, scaled(width(src), width(&tile), step_x));
            cell.bottom = cell.top + higher(1, scaled(height(src), height(&tile), step_y));
            if (!blit(dc, source, &tile, &cell, transparent)) return FALSE;
        }
    }
    return TRUE;
}

static BOOL nine_slice(const ThemePart *part, const Sprite *sprite, HDC dc, HDC source,
                       const RECT *clip, const RECT *dst, int sizing)
{
    const RECT *src = &sprite->source;
    int l = 0, r = 0, t = 0, b = 0;
    MsProperty p;
    if (property(part, TMT_SIZINGMARGINS, TMT_MARGINS, &p) && p.data && p.size >= 16) {
        l = lower(higher(0, MsThemeReadI32(p.data)), width(src));
        r = lower(higher(0, MsThemeReadI32(p.data + 4)), width(src));
        t = lower(higher(0, MsThemeReadI32(p.data + 8)), height(src));
        b = lower(higher(0, MsThemeReadI32(p.data + 12)), height(src));
    }
    if (sprite->image->mirror) { int swap = l; l = r; r = swap; }
    fit_edges(width(src), &l, &r);
    fit_edges(height(src), &t, &b);
    int dl = lower(DRAW_LIMIT, scaled(l, part->dpi, sprite->dpi));
    int dr = lower(DRAW_LIMIT, scaled(r, part->dpi, sprite->dpi));
    int dt = lower(DRAW_LIMIT, scaled(t, part->dpi, sprite->dpi));
    int db = lower(DRAW_LIMIT, scaled(b, part->dpi, sprite->dpi));
    fit_edges(width(dst), &dl, &dr);
    fit_edges(height(dst), &dt, &db);
    int sx[] = {src->left, src->left + l, src->right - r, src->right};
    int sy[] = {src->top, src->top + t, src->bottom - b, src->bottom};
    int dx[] = {dst->left, dst->left + dl, dst->right - dr, dst->right};
    int dy[] = {dst->top, dst->top + dt, dst->bottom - db, dst->bottom};
    BOOL border = value(part, TMT_BORDERONLY, TMT_BOOL, FALSE);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            if (border && x == 1 && y == 1) continue;
            RECT to = {dx[x], dy[y], dx[x + 1], dy[y + 1]};
            RECT from = {sx[x], sy[y], sx[x + 1], sy[y + 1]};
            int tw = sizing == SIZING_TILE && x == 1 ? higher(1, scaled(width(&from), part->dpi, sprite->dpi)) : 0;
            int th = sizing == SIZING_TILE && y == 1 ? higher(1, scaled(height(&from), part->dpi, sprite->dpi)) : 0;
            if (!paint_patch(dc, source, clip, &to, &from, sprite->image->transparent, tw, th)) return FALSE;
        }
    }
    return TRUE;
}

static BOOL fill(HDC dc, const RECT *rect, COLORREF color)
{
    if (!width(rect) || !height(rect)) return TRUE;
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return FALSE;
    BOOL painted = FillRect(dc, rect, brush);
    DeleteObject(brush);
    return painted;
}

/* The GDI gradient entry point uses Win32 TRIVERTEX and GRADIENT_RECT. */
typedef struct { LONG x, y; USHORT red, green, blue, alpha; } GradientVertex;
typedef struct { ULONG start, end; } GradientRect;
GDIAPI BOOL GdiGradientFill(HDC, GradientVertex *, ULONG, void *, ULONG, ULONG);

static GradientVertex vertex(int x, int y, COLORREF color)
{
    return (GradientVertex){x, y, GetRValue(color) << 8, GetGValue(color) << 8,
                            GetBValue(color) << 8, 0};
}

static HRESULT gradient(const ThemePart *part, HDC dc, const RECT *rect, BOOL vertical)
{
    int colors[5], weights[4];
    int count = 0, total = 0;
    for (; count < (int)ARRAYSIZE(colors); ++count)
        if (!scalar(part, TMT_GRADIENTCOLOR1 + count, TMT_COLOR, &colors[count])) break;
    if (!count) return NOT_FOUND;
    if (count == 1) return fill(dc, rect, colors[0]) ? S_OK : E_FAIL;
    for (int i = 0; i < count - 1; ++i) {
        weights[i] = lower(higher(value(part, TMT_GRADIENTRATIO1 + i, TMT_INT, 1), 0), 100);
        total += weights[i];
    }
    if (!total) return fill(dc, rect, colors[count - 1]) ? S_OK : E_FAIL;
    int length = vertical ? height(rect) : width(rect);
    int start = 0, weight = 0;
    for (int i = 0; i < count - 1; ++i) {
        weight += weights[i];
        int end = length * weight / total;
        if (start == end) continue;
        RECT strip = *rect;
        if (vertical) { strip.top += start; strip.bottom = rect->top + end; }
        else { strip.left += start; strip.right = rect->left + end; }
        GradientVertex stops[2] = {vertex(strip.left, strip.top, colors[i]),
                                   vertex(strip.right, strip.bottom, colors[i + 1])};
        GradientRect mesh = {0, 1};
        if (!GdiGradientFill(dc, stops, 2, &mesh, 1, vertical ? 1 : 0)) return E_FAIL;
        start = end;
    }
    return S_OK;
}

static int border_thickness(const ThemePart *part)
{
    int border = lower(higher(value(part, TMT_BORDERSIZE, TMT_INT, 1), 0), DRAW_LIMIT);
    return lower(DRAW_LIMIT, scaled(border, part->dpi, 96));
}

static HRESULT paint_borderfill(const ThemePart *part, HDC dc, const RECT *rect, DWORD flags)
{
    int shape = value(part, TMT_BORDERTYPE, TMT_ENUM, BORDER_RECT);
    int mode = value(part, TMT_FILLTYPE, TMT_ENUM, FILL_SOLID);
    int border = flags & DTBG_OMITBORDER ? 0 : border_thickness(part);
    int border_color = 0, fill_color = 0;
    BOOL content = !(flags & DTBG_OMITCONTENT);
    if (shape < BORDER_RECT || shape > BORDER_ELLIPSE || mode < FILL_SOLID || mode > FILL_HORZGRADIENT)
        return E_NOTIMPL;
    if (shape != BORDER_RECT && mode != FILL_SOLID) return E_NOTIMPL;
    if (border && !scalar(part, TMT_BORDERCOLOR, TMT_COLOR, &border_color)) return NOT_FOUND;
    if (content && mode == FILL_SOLID && !scalar(part, TMT_FILLCOLOR, TMT_COLOR, &fill_color)) return NOT_FOUND;
    if (shape != BORDER_RECT) {
        HPEN pen = border ? CreatePen(PS_SOLID, border, border_color) : GetStockObject(NULL_PEN);
        HBRUSH brush = content ? CreateSolidBrush(fill_color) : GetStockObject(NULL_BRUSH);
        BOOL painted = FALSE;
        if (pen && brush) {
            HGDIOBJ old_pen = SelectObject(dc, pen), old_brush = SelectObject(dc, brush);
            int roundw = lower(DRAW_LIMIT, higher(0, value(part, TMT_ROUNDCORNERWIDTH, TMT_INT, 0)));
            int roundh = lower(DRAW_LIMIT, higher(0, value(part, TMT_ROUNDCORNERHEIGHT, TMT_INT, 0)));
            if (shape == BORDER_ROUNDRECT)
                painted = RoundRect(dc, rect->left, rect->top, rect->right, rect->bottom, roundw, roundh);
            else painted = Ellipse(dc, rect->left, rect->top, rect->right, rect->bottom);
            SelectObject(dc, old_pen);
            SelectObject(dc, old_brush);
        }
        if (border && pen) DeleteObject(pen);
        if (content && brush) DeleteObject(brush);
        return painted ? S_OK : E_FAIL;
    }
    RECT inside = *rect;
    int l = border, r = border, t = border, b = border;
    fit_edges(width(rect), &l, &r);
    fit_edges(height(rect), &t, &b);
    inside.left += l; inside.right -= r;
    inside.top += t; inside.bottom -= b;
    if (border) {
        RECT edges[] = {{rect->left, rect->top, rect->right, inside.top},
                        {rect->left, inside.bottom, rect->right, rect->bottom},
                        {rect->left, inside.top, inside.left, inside.bottom},
                        {inside.right, inside.top, rect->right, inside.bottom}};
        for (unsigned i = 0; i < ARRAYSIZE(edges); ++i)
            if (!fill(dc, &edges[i], border_color)) return E_FAIL;
    }
    if (!content || width(&inside) <= 0 || height(&inside) <= 0) return S_OK;
    if (mode == FILL_SOLID) return fill(dc, &inside, fill_color) ? S_OK : E_FAIL;
    return gradient(part, dc, &inside, mode == FILL_VERTGRADIENT);
}

static SIZE glyph_size(const ThemePart *part, const Sprite *sprite)
{
    return (SIZE){higher(1, scaled(width(&sprite->source), part->dpi, sprite->dpi)),
                  higher(1, scaled(height(&sprite->source), part->dpi, sprite->dpi))};
}

static HRESULT paint_image(const ThemePart *part, const Sprite *sprite, HDC dc,
                           const RECT *clip, const RECT *bounds, int sizing, BOOL glyph)
{
    HDC source = CreateCompatibleDC(dc);
    if (!source) return E_OUTOFMEMORY;
    HGDIOBJ old = SelectObject(source, sprite->image->bitmap);
    if (!old || old == (HGDIOBJ)(LONG_PTR)-1) {
        DeleteDC(source);
        return E_FAIL;
    }
    SIZE size = glyph ? glyph_size(part, sprite)
                      : desired_size(part, sprite, sizing, bounds);
    if (glyph && (size.cx > width(bounds) || size.cy > height(bounds))) {
        int w = width(bounds), h = height(bounds);
        if ((int64_t)w * size.cy < (int64_t)h * size.cx)
            size = (SIZE){w, higher(1, scaled(size.cy, w, size.cx))};
        else
            size = (SIZE){higher(1, scaled(size.cx, h, size.cy)), h};
    }
    RECT dst = aligned_rect(part, bounds, size);
    BOOL painted;
    if (sizing == SIZING_TRUE) {
        painted = TRUE;
        if (!glyph && value(part, TMT_BGFILL, TMT_BOOL, FALSE)) {
            int color;
            if (scalar(part, TMT_FILLCOLOR, TMT_COLOR, &color)) painted = fill(dc, bounds, color);
        }
        if (painted) painted = paint_patch(dc, source, clip, &dst, &sprite->source,
                                            sprite->image->transparent, 0, 0);
    } else painted = nine_slice(part, sprite, dc, source, clip, &dst, sizing);
    SelectObject(source, old);
    DeleteDC(source);
    return painted ? S_OK : E_FAIL;
}

static HRESULT paint_background(const ThemePart *part, HDC dc, const RECT *bounds,
                                const RECT *clip, DWORD flags, BOOL force_stretch)
{
    int bg, sizing = SIZING_STRETCH;
    Sprite image, glyph;
    if (!scalar(part, TMT_BGTYPE, TMT_ENUM, &bg)) return NOT_FOUND;
    if (bg < BG_IMAGEFILE || bg > BG_NONE) return E_NOTIMPL;
    BOOL draw_background = !value(part, TMT_GLYPHONLY, TMT_BOOL, FALSE);
    int glyph_type = value(part, TMT_GLYPHTYPE, TMT_ENUM, GLYPH_NONE);
    if (glyph_type != GLYPH_NONE && glyph_type != GLYPH_IMAGE) return E_NOTIMPL;
    if (!draw_background && glyph_type == GLYPH_NONE && bg != BG_NONE) return NOT_FOUND;
    if (draw_background && bg == BG_IMAGEFILE) {
        sizing = force_stretch ? SIZING_STRETCH : value(part, TMT_SIZINGTYPE, TMT_ENUM, SIZING_STRETCH);
        if (sizing < SIZING_TRUE || sizing > SIZING_TILE) return E_NOTIMPL;
        HRESULT hr = load_sprite(part, bounds, FALSE, flags, &image);
        if (FAILED(hr)) return hr;
    }
    BOOL draw_glyph = glyph_type == GLYPH_IMAGE;
    if (draw_glyph) {
        HRESULT hr = load_sprite(part, bounds, TRUE, flags, &glyph);
        /* An integrated glyph needs no second sprite when only IMAGEFILE is
         * present. Decorated WINDOW images use this arrangement. */
        if (hr == NOT_FOUND && draw_background && bg == BG_IMAGEFILE) draw_glyph = FALSE;
        else if (FAILED(hr)) return hr;
    }
    if (draw_background && bg != BG_NONE) {
        HRESULT hr = bg == BG_BORDERFILL ? paint_borderfill(part, dc, bounds, flags)
                      : paint_image(part, &image, dc, clip, bounds, sizing, FALSE);
        if (FAILED(hr)) return hr;
    }
    if (draw_glyph) return paint_image(part, &glyph, dc, clip, bounds, SIZING_TRUE, TRUE);
    return S_OK;
}

HRESULT MsThemeDrawBackground(MsThemeDrawCache *cache, const MsTheme *theme, int cls,
                              UINT dpi, HDC dc, int part, int state, const RECT *bounds,
                              const DTBGOPTS *opts, BOOL force_stretch)
{
    if (!theme || !dc || !bounds || !bounded_rect(bounds) || !dpi || dpi > DRAW_LIMIT ||
        (opts && (opts->dwSize != sizeof(*opts) || (opts->dwFlags & ~DTBG_VALID)))) return E_INVALIDARG;
    if (!MsThemePartDefined(theme, cls, part, state)) return NOT_FOUND;
    if (!width(bounds) || !height(bounds)) return S_OK;
    DWORD flags = opts ? opts->dwFlags : 0;
    if (flags & DTBG_COMPUTINGREGION) return E_NOTIMPL;
    int save = SaveDC(dc);
    if (!save) return E_FAIL;
    int result = IntersectClipRect(dc, bounds->left, bounds->top, bounds->right, bounds->bottom);
    if (result && (flags & DTBG_CLIPRECT)) {
        int left = higher(bounds->left, opts->rcClip.left), right = lower(bounds->right, opts->rcClip.right);
        int top = higher(bounds->top, opts->rcClip.top), bottom = lower(bounds->bottom, opts->rcClip.bottom);
        if (left >= right || top >= bottom) result = IntersectClipRect(dc, 0, 0, 0, 0);
        else result = IntersectClipRect(dc, left, top, right, bottom);
    }
    RECT clip;
    if (result) result = GetClipBox(dc, &clip);
    HRESULT hr = E_FAIL;
    if (result) {
        MsThemeDrawCache temporary = {0};
        ThemePart part_info = {cache ? cache : &temporary, theme, cls, part, state, dpi};
        AcquireSRWLockExclusive(&part_info.cache->lock);
        hr = paint_background(&part_info, dc, bounds, &clip, flags, force_stretch);
        ReleaseSRWLockExclusive(&part_info.cache->lock);
        clear_cache(&temporary);
    }
    RestoreDC(dc, save);
    return hr;
}

static void include_glyph_size(ThemePart *part, const RECT *bounds, SIZE *size)
{
    if (value(part, TMT_GLYPHTYPE, TMT_ENUM, GLYPH_NONE) != GLYPH_IMAGE) return;
    Sprite glyph;
    if (FAILED(load_sprite(part, bounds, TRUE, 0, &glyph))) return;

    SIZE extent = glyph_size(part, &glyph);
    if (!value(part, TMT_GLYPHONLY, TMT_BOOL, FALSE)) {
        MsProperty margins;
        if (property(part, TMT_SIZINGMARGINS, TMT_MARGINS, &margins) &&
            margins.data && margins.size >= 16) {
            int left = lower(DRAW_LIMIT, higher(0, MsThemeReadI32(margins.data)));
            int right = lower(DRAW_LIMIT, higher(0, MsThemeReadI32(margins.data + 4)));
            /* The top and bottom slices already belong to the plate's
             * natural height. The glyph is drawn over them. */
            extent.cx += scaled(left + right, part->dpi, 96);
        }
    }
    size->cx = higher(size->cx, extent.cx);
    size->cy = higher(size->cy, extent.cy);
}

HRESULT MsThemeDrawPartSize(MsThemeDrawCache *cache, const MsTheme *theme, int cls,
                            UINT dpi, int part, int state, const RECT *bounds,
                            THEMESIZE kind, SIZE *size, BOOL force_stretch)
{
    if (!theme || !size || kind < TS_MIN || kind > TS_DRAW || !bounded_rect(bounds) ||
        !dpi || dpi > DRAW_LIMIT) return E_INVALIDARG;
    if (!MsThemePartDefined(theme, cls, part, state)) return NOT_FOUND;
    MsThemeDrawCache temporary = {0};
    ThemePart part_info = {cache ? cache : &temporary, theme, cls, part, state, dpi};
    int bg;
    if (!scalar(&part_info, TMT_BGTYPE, TMT_ENUM, &bg)) return NOT_FOUND;
    if (bg == BG_NONE) { *size = (SIZE){0, 0}; return S_OK; }
    if (bg == BG_BORDERFILL) {
        int border = border_thickness(&part_info);
        *size = kind == TS_DRAW && bounds ? (SIZE){width(bounds), height(bounds)}
                                          : (SIZE){2 * border, 2 * border};
        return S_OK;
    }
    if (bg != BG_IMAGEFILE) return E_NOTIMPL;
    SIZE minimum;
    if (kind == TS_MIN && dimensions(&part_info, TMT_MINSIZE, &minimum)) {
        *size = (SIZE){scaled(minimum.cx, dpi, 96), scaled(minimum.cy, dpi, 96)};
        AcquireSRWLockExclusive(&part_info.cache->lock);
        include_glyph_size(&part_info, bounds, size);
        ReleaseSRWLockExclusive(&part_info.cache->lock);
        clear_cache(&temporary);
        return S_OK;
    }
    AcquireSRWLockExclusive(&part_info.cache->lock);
    Sprite sprite;
    HRESULT hr = load_sprite(&part_info, bounds, FALSE, 0, &sprite);
    if (SUCCEEDED(hr)) {
        int sizing = force_stretch ? SIZING_STRETCH : value(&part_info, TMT_SIZINGTYPE, TMT_ENUM, SIZING_STRETCH);
        *size = kind == TS_DRAW ? desired_size(&part_info, &sprite, sizing, bounds)
              : (SIZE){scaled(width(&sprite.source), dpi, sprite.dpi),
                       scaled(height(&sprite.source), dpi, sprite.dpi)};
        if (kind != TS_DRAW) include_glyph_size(&part_info, bounds, size);
    }
    ReleaseSRWLockExclusive(&part_info.cache->lock);
    clear_cache(&temporary);
    return hr;
}

BOOL MsThemeDrawIsTransparent(MsThemeDrawCache *cache, const MsTheme *theme, int cls,
                              UINT dpi, int part, int state)
{
    if (!theme || !dpi || dpi > DRAW_LIMIT ||
        !MsThemePartDefined(theme, cls, part, state)) return FALSE;
    MsThemeDrawCache temporary = {0};
    ThemePart part_info = {cache ? cache : &temporary, theme, cls, part, state, dpi};
    int bg;
    if (!scalar(&part_info, TMT_BGTYPE, TMT_ENUM, &bg)) return FALSE;
    if (bg == BG_NONE || value(&part_info, TMT_GLYPHONLY, TMT_BOOL, FALSE)) return TRUE;
    if (bg == BG_BORDERFILL) return value(&part_info, TMT_BORDERTYPE, TMT_ENUM, BORDER_RECT) != BORDER_RECT;
    if (bg != BG_IMAGEFILE) return FALSE;
    if (value(&part_info, TMT_BORDERONLY, TMT_BOOL, FALSE)) return TRUE;
    AcquireSRWLockExclusive(&part_info.cache->lock);
    Sprite sprite;
    BOOL transparent = FALSE;
    if (SUCCEEDED(load_sprite(&part_info, NULL, FALSE, 0, &sprite)) && sprite.image->transparent) {
        for (int y = sprite.source.top; y < sprite.source.bottom && !transparent; ++y) {
            for (int x = sprite.source.left; x < sprite.source.right; ++x) {
                if ((sprite.image->pixels[(size_t)y * sprite.image->width + x] >> 24) != 255) {
                    transparent = TRUE;
                    break;
                }
            }
        }
    }
    ReleaseSRWLockExclusive(&part_info.cache->lock);
    clear_cache(&temporary);
    return transparent;
}
