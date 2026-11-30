/* Shared geometry, navigation controls and gallery tiles for Photos. */
#define THUMB ((int)NOVA_WM_PHOTOS_THUMB_SIDE)

static GdiRect intersect(GdiRect a, GdiRect b)
{
    int x = a.x > b.x ? a.x : b.x, y = a.y > b.y ? a.y : b.y;
    int right = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    int bottom = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return PHOTOS_RECT(x, y, right > x ? right - x : 0, bottom > y ? bottom - y : 0);
}

bool PhotosDimensionsFit(GdiRect c, bool strip)
{
    return c.w > 32 && c.w <= 32768 && c.h <= 32768 &&
           c.h > PHOTOS_TOOLBAR + (strip ? PHOTOS_STRIP : 0) + 32;
}

static void arrow(GdiRect b, bool right)
{
    int cx = b.x + b.w / 2, cy = b.y + b.h / 2, d = right ? 1 : -1;
    GdiLine((GdiPoint){ (cx - 2 * d) * 16, (cy - 5) * 16 }, (GdiPoint){ (cx + 3 * d) * 16, cy * 16 }, 22, UI_TEXT);
    GdiLine((GdiPoint){ (cx + 3 * d) * 16, cy * 16 }, (GdiPoint){ (cx - 2 * d) * 16, (cy + 5) * 16 }, 22, UI_TEXT);
}

static GdiRect at(GdiRect c, GdiRect r)
{
    return PHOTOS_RECT(c.x + r.x, c.y + r.y, r.w, r.h);
}

void PhotosPaintToolbar(GdiRect c, const char *title, const char *info)
{
    GdiFillRect(PHOTOS_RECT(c.x, c.y, c.w, PHOTOS_TOOLBAR), UI_PANEL);
    GdiFillRect(PHOTOS_RECT(c.x, c.y + PHOTOS_TOOLBAR - 1, c.w, 1), UI_LINE);
    if (!info) {
        GdiTextT(c.x + 16, c.y + 14, title, UI_TEXT);
        return;
    }
    UiPaintButton(at(c, PhotosGalleryButton()), "All pictures", false);
    GdiTextT(c.x + 146, c.y + 14, title, UI_TEXT);
    GdiTextT(c.x + c.w - 100 - GdiTextW(info), c.y + 14, info, UI_TEXT2);
    GdiRect p = at(c, PhotosPrevButton(c)), n = at(c, PhotosNextButton(c));
    UiPaintButton(p, "", false);
    UiPaintButton(n, "", false);
    arrow(p, false);
    arrow(n, true);
}

void PhotosPaintGalleryEmpty(GdiRect area)
{
    GdiTextCenter(area.x, area.y + 60, area.w, "No pictures or icons in C:\\Pictures.", UI_TEXT3);
}

void PhotosPaintTile(GdiRect tile)
{
    GdiRoundRect(tile, 6, UI_CARD, GDI_TRANSPARENT);
}

void PhotosPaintTileLabel(GdiRect tile, const char *name)
{
    GdiRect saved = GdiClipRect();
    GdiRect label = intersect(PhotosTileLabel(tile), saved);
    if (label.w <= 0 || label.h <= 0) return;
    GdiSetClip(label);
    GdiTextCenter(tile.x, tile.y + THUMB + 22, tile.w, name, UI_TEXT2);
    GdiSetClip(saved);
}

void PhotosPaintChecker(GdiRect r)
{
    GdiFillRect(r, GDI_C(0x30, 0x30, 0x30));
    for (int y = 0; y < r.h; y += 8)
        for (int x = (y / 8) % 2 * 8; x < r.w; x += 16)
            GdiFillRect(PHOTOS_RECT(r.x + x, r.y + y, x + 8 <= r.w ? 8 : r.w - x, y + 8 <= r.h ? 8 : r.h - y),
                        GDI_C(0x38, 0x38, 0x38));
}

void PhotosPaintImageError(GdiRect view, bool supported)
{
    const char *message = supported ? "This image could not be decoded." : "This file is not a picture NovaOS can show.";
    GdiTextCenter(view.x, view.y + view.h / 2 - 8, view.w, message, UI_TEXT2);
}
