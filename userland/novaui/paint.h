/*
 * paint.h — drawing: shapes, pictures and text
 *
 * Shapes are anti-aliased (coverage from a signed distance to the edge).
 *
 * Part of novaui.dll (novaui.h includes this).
 */

#pragma once

#include "../../kernel/gdi/gdi.h"

/* -----------------------------------------------------------------------
 * Where drawing goes
 * ----------------------------------------------------------------------- */
/* The surface is a window's client area while the app paints it (novaui.h);
 * with this it is @px: @dev of a picture in device pixels, rows without a
 * gap, at @scale of them per logical one, 0x00RRGGBB (@bgr) or 0x00BBGGRR */
void UiSurface(UINT32 *px, GdiRect dev, int scale, bool bgr);

/* Clip all drawing to a logical rectangle (e.g. a window's client area). */
void GdiSetClip(GdiRect r);
void GdiResetClip(void);
bool GdiInClip(GdiRect r);
GdiRect GdiClipRect(void);           /* (logical, rounded out) */

/* The part of the surface that is drawn now (NULL: all of it): clips stay
 * inside it.  False: that is none of it.  Spoiled: a backdrop blur since
 * then read pixels outside it, which are the last picture's, so the whole
 * must be drawn. */
bool GdiSetBounds(const GdiRect *r);
bool GdiBoundsSpoiled(void);

GdiColor GdiLerp(GdiColor a, GdiColor b, int t);   /* t = 0..255 */

/* -----------------------------------------------------------------------
 * Filled shapes (all anti-aliased where edges are not pixel-aligned)
 * ----------------------------------------------------------------------- */
void GdiFillRect  (GdiRect r, GdiColor c);
void GdiAlphaFill (GdiRect r, GdiColor c, int alpha);

/* Rounded rectangle: fill and/or a 1-logical-pixel border.
 * Pass GDI_TRANSPARENT for either to skip it. */
void GdiRoundRect (GdiRect r, int rad, GdiColor fill, GdiColor border);
void GdiRoundAlpha(GdiRect r, int rad, GdiColor c, int alpha);
void GdiRoundGradV(GdiRect r, int rad, GdiColor top, GdiColor bottom);
/* A 1-logical-pixel border at opacity @alpha (hairlines on glass) */
void GdiRoundBorderAlpha(GdiRect r, int rad, GdiColor c, int alpha);

/* Frosted glass: blur what is already drawn under the rounded rectangle
 * (radius about @blur logical px), then tint it with @tint at opacity
 * @tint_alpha (0..255). */
void GdiBackdrop(GdiRect r, int rad, int blur, GdiColor tint, int tint_alpha);

/* Soft shadow around a rounded rectangle: opacity `alpha` at the edge,
 * fading to zero `blur` logical pixels outside it. */
void GdiDropShadow(GdiRect r, int rad, int blur, int alpha);
/* The same, for a shadow under an opaque shape @cover (with corner radius
 * @cover_rad) drawn next: skips what that shape will hide. */
void GdiDropShadowAround(GdiRect r, int rad, int blur, int alpha, GdiRect cover, int cover_rad);

void GdiFillCircle(int cx, int cy, int rad, GdiColor c);

/* Filled polygon, vertices in 1/16 logical pixels (see GDI_PT). */
void GdiFillPolygon(const GdiPoint *pts, int n, GdiColor c);

/* Anti-aliased line segment; endpoints and width in 1/16 logical px.
 * (GdiPoint){ x * 16 + 8, y * 16 + 8 } is a pixel's centre. */
void GdiLine(GdiPoint a, GdiPoint b, int width16, GdiColor c);

/* Blit a user window bitmap (GdiColor/COLORREF pixels) into a logical rect:
 * @k pixels per logical pixel (1, or a DPI-aware program's 2 at 192 DPI),
 * (dst.w * k) x (dst.h * k) source pixels */
void GdiBlitBGRAScaled(GdiRect dst, const UINT32 *src, int src_stride, int k);
/* The same over what is drawn there already: each source pixel's high
 * byte is its opacity, and its colour is multiplied by that already (a
 * program's window on frosted glass) */
void GdiBlendBGRAScaled(GdiRect dst, const UINT32 *src, int src_stride, int k);

/* Draw a w x h image of straight-alpha 0xAARRGGBB pixels scaled into the
 * logical rect @dst at device resolution (area-averaged when shrinking,
 * bilinear when enlarging), blending by alpha. */
void GdiDrawImage(GdiRect dst, const UINT32 *px, int w, int h);
/* A picture of coverage only (8 bits a pixel, w x h, @k pixels per logical
 * one) in one colour: text that a program drew */
void GdiDrawMask(int x, int y, const UINT8 *cov, int w, int h, int k, GdiColor c);

/* -----------------------------------------------------------------------
 * Text — Inter, 13px on a 16px line; (x, y) is the top of the line box
 * ----------------------------------------------------------------------- */
#define GDI_FONT_H  16

void GdiText      (int x, int y, const char *s, GdiColor fg, GdiColor bg);
void GdiTextT     (int x, int y, const char *s, GdiColor fg);
void GdiTextBold  (int x, int y, const char *s, GdiColor fg);
void GdiTextCenter(int x, int y, int w, const char *s, GdiColor fg);
/* Text over pictures: a soft, blurred black drop shadow (opacity @shadow,
 * 0..255) one pixel below, then the text. */
void GdiTextShadow      (int x, int y, const char *s, GdiColor fg, int shadow);
void GdiTextShadowCenter(int x, int y, int w, const char *s, GdiColor fg, int shadow);
int  GdiTextW     (const char *s);      /* logical width, regular */
int  GdiTextBoldW (const char *s);      /* logical width, bold */

/* Heading text (Inter SemiBold 24px) on a 30px line box at (x, y). */
#define GDI_LARGE_H 30
void GdiTextLarge (int x, int y, const char *s, GdiColor fg);
int  GdiTextLargeW(const char *s);

/* Monospace text (Cascadia Mono).  Character cells are GdiMonoCellW256()
 * 1/256-logical-pixels wide, so column c starts at x + c * cell / 256. */
void GdiTextMono  (int x, int y, const char *s, GdiColor fg);
void GdiTextMonoN (int x, int y, const char *s, int n, GdiColor fg);
int  GdiMonoCellW256(void);

/* @s, regular, as coverage only, for whoever draws it in a colour of its own:
 * 8 bits a pixel at @scale pixels per logical one, into @out, @cap_w x
 * GDI_FONT_H * @scale, which begins @left logical pixels before the text.
 * Returns how many pixels of a row hold any (rows stay @cap_w long) */
int UiTextMask(const char *s, int scale, int left, UINT8 *out, int cap_w);

/* -----------------------------------------------------------------------
 * More shapes and pictures
 * ----------------------------------------------------------------------- */
void GdiGradientV(GdiRect r, GdiColor top, GdiColor bottom);
void GdiVLine(int x, int y0, int y1, GdiColor c);

/* Fill everything inside `r` below the curve y = fn(x): x and the result
 * are in 1/256 logical pixels.  Used for smooth wallpaper shapes. */
typedef int (*GdiCurveFn)(int x_256, void *ctx);
void GdiFillUnderCurve(GdiRect r, GdiCurveFn fn, void *ctx, GdiColor c);

/* The same, unscaled: one image pixel per device pixel, at logical (x, y). */
void GdiDrawImageDevice(int x, int y, const UINT32 *px, int w, int h);
/* Enlarged k times, each image pixel a sharp k x k block of device pixels. */
void GdiDrawImageZoom(int x, int y, const UINT32 *px, int w, int h, int k);
