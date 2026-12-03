/* GDI-only icon artwork for ordinary compositor surfaces. */
#pragma once

#include "../gdi/gdi.h"
#include "../../include/nova_wm_icon.h"

void AppDrawGlyph(Glyph glyph, int x, int y, int size, GdiColor color);

/* ARGB is a separately supplied (size * GdiScale())-square device image,
 * sampled by IconExport for that exact logical size and target scale. */
void AppPaintIcon(const NovaWmIconPaint *icon, const UINT32 *pixels, int x, int y, int size);
