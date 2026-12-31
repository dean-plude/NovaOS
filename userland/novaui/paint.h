/*
 * paint.h — drawing that only programs do: text, gradients, curves and
 * pictures as they are.  The shapes that window frames are made of too are
 * in kernel/gdi/gdi.h
 *
 * Part of novaui.dll (novaui.h includes this).
 */

#pragma once

#include "../../kernel/gdi/gdi.h"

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
 * Shapes and pictures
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
