/*
 * surface.h — between novaui.dll's two halves: window.c talks to Windows
 * (windows.h), surface.c to the drawing and the app (gdi.h).  The two
 * headers do not go together, so this one names neither's types.
 */
#pragma once

struct WND;

typedef struct {
    int vk, scan, extended, shift, ctrl, alt, altgr;
    unsigned short wch;                  /* the character typed, or 0 */
} NuiKey;

/* surface.c, called by window.c */
struct WND *nui_new(void *hwnd, unsigned bg, int scale);
void  nui_free(struct WND *w);           /* calls on_close */
/* Draw @w's client area into @px: @w_px x @h_px pixels, 0x00RRGGBB, rows
 * from the top with no gap */
void  nui_paint(struct WND *w, unsigned *px, int w_px, int h_px);
/* The same as 0xAARRGGBB, colours multiplied by the opacity, for a glass
 * window; @tmp: as large, for its own use */
void  nui_paint_glass(struct WND *w, unsigned *px, unsigned *tmp, int w_px, int h_px);
void  nui_mouse(struct WND *w, int msg, int x_px, int y_px);
void  nui_wheel(struct WND *w, int msg, int x_px, int y_px, int notches);
int   nui_glass(const struct WND *w);     /* its colour behind the glass | 1 << 24, or 0 */
int   nui_scale_of(const struct WND *w);
void  nui_key(struct WND *w, const NuiKey *k);
int   nui_tick(struct WND *w);
void  nui_open(struct WND *w, const char *what);
void  nui_active(struct WND *w, int on);
void  nui_scale(struct WND *w, int scale);
void  nui_layer(struct WND *w, int glass);
int   nui_by_hand(const struct WND *w);
int   nui_wants_moves(const struct WND *w);
int   nui_wants_right(const struct WND *w);
int   nui_wants_alt(const struct WND *w);
void *nui_hwnd(const struct WND *w);

/* window.c, called by surface.c */
void *nui_alloc(unsigned long long n, int zero);
void  nui_release(void *p);
void  nui_redraw(void);                  /* every window of the app's, soon (any thread) */
void  nui_client_size(void *hwnd, int *w_px, int *h_px);
unsigned nui_modifiers(void);            /* bit 0 Shift, 1 Ctrl, 2 Alt, 3 Caps Lock */
