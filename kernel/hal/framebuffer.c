/*
 * framebuffer.c — GOP framebuffer text console
 *
 * Font: we embed a subset of the standard PC VGA 8×16 font (256 glyphs,
 * 16 bytes per glyph, each byte is one row of 8 pixels).
 * Only ASCII 0x20–0x7E (printable characters) are included.
 * The font data below is derived from the classic IBM PC BIOS font,
 * which is in the public domain.
 */

#include "framebuffer.h"
#include "../include/types.h"
#include "../arch/x86_64/cpu.h"

#include "../../include/boot_font.h"

/* -----------------------------------------------------------------------
 * Framebuffer state
 * ----------------------------------------------------------------------- */

#define FONT_W  8
#define FONT_H  16

static void draw_char_scaled(int x, int y, char c, int scale, FbColor fg, FbColor bg);

static struct {
    uint32_t       *base;           /* Kernel virtual address */
    uint32_t        width;
    uint32_t        height;
    uint32_t        stride;         /* pixels per scanline */
    bool            bgr;            /* true = BGRX, false = RGBX */
    bool            ready;

    /* Text cursor */
    int             cursor_col;
    int             cursor_row;
    int             cols;           /* screen width in characters */
    int             rows;           /* screen height in characters */

    FbColor         fg;
    FbColor         bg;
} fb;

/* -----------------------------------------------------------------------
 * Color adjustment for pixel format
 * ----------------------------------------------------------------------- */
static uint32_t fb_color_pixel(FbColor c)
{
    /* FB_COLOR packs little-endian bytes [R,G,B,0], which RGB hardware
     * (byte0 = Red) wants as-is; BGR hardware (byte0 = Blue) needs R/B
     * swapped. */
    uint32_t r = (c >>  0) & 0xFF;
    uint32_t g = (c >>  8) & 0xFF;
    uint32_t b = (c >> 16) & 0xFF;
    if (fb.bgr)
        return (r << 16) | (g << 8) | b;   /* byte0 = Blue */
    return c;                              /* byte0 = Red */
}

/* -----------------------------------------------------------------------
 * fb_init
 * ----------------------------------------------------------------------- */
void fb_init(const BootFramebuffer *bfb)
{
    if (!bfb || !bfb->base) {
        fb.ready = false;
        return;
    }

    fb.base   = (uint32_t *)(PHYSMAP_BASE + bfb->base);
    fb.width  = bfb->width;
    fb.height = bfb->height;
    fb.stride = bfb->pixels_per_scanline;
    fb.bgr    = (bfb->pixel_format == 0);  /* 0 = BGR */
    fb.ready  = true;
    fb.cols   = (int)(bfb->width  / FONT_W);
    fb.rows   = (int)(bfb->height / FONT_H);
    fb.fg     = FB_BOOT_FG;
    fb.bg     = FB_BOOT_BG;
    fb.cursor_col = 0;
    fb.cursor_row = 0;

    fb_clear(fb.bg);
}

bool fb_available(void) { return fb.ready; }

/* -----------------------------------------------------------------------
 * fb_get_raw — expose raw VRAM surface to GDI subsystem
 * ----------------------------------------------------------------------- */
void fb_get_raw(FbRawSurface *out)
{
    if (!out) return;
    out->vram   = fb.base;
    out->width  = (int)fb.width;
    out->height = (int)fb.height;
    out->stride = (int)fb.stride;
    out->bgr    = fb.bgr;
}

void fb_set_surface(uint64_t phys, uint32_t width, uint32_t height,
                    uint32_t stride, bool bgr)
{
    if (!fb.ready) return;
    fb.base   = (uint32_t *)(PHYSMAP_BASE + phys);
    fb.width  = width;
    fb.height = height;
    fb.stride = stride;
    fb.bgr    = bgr;
    fb.cols   = (int)(width  / FONT_W);
    fb.rows   = (int)(height / FONT_H);
    if (fb.cursor_col >= fb.cols) fb.cursor_col = 0;
    if (fb.cursor_row >= fb.rows) fb.cursor_row = fb.rows - 1;
}

/* -----------------------------------------------------------------------
 * fb_draw_string — draw string with solid background
 * ----------------------------------------------------------------------- */
void fb_draw_string(int x, int y, const char *s, FbColor fg, FbColor bg)
{
    fb_draw_string_scaled(x, y, s, 1, fg, bg);
}

void fb_draw_string_scaled(int x, int y, const char *s, int scale, FbColor fg, FbColor bg)
{
    if (!fb.ready || !s || scale <= 0) return;
    for (; *s; s++, x += FONT_W * scale)
        draw_char_scaled(x, y, *s, scale, fg, bg);
}

/* -----------------------------------------------------------------------
 * fb_draw_string_trans — draw string, transparent background.
 * Only foreground (set) pixels are written; the background is preserved.
 * ----------------------------------------------------------------------- */
void fb_draw_string_trans(int x, int y, const char *s, FbColor fg)
{
    if (!fb.ready || !s) return;
    uint32_t px = fb_color_pixel(fg);
    for (; *s; s++, x += FONT_W) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c > 0x7E) continue;
        const uint8_t *glyph = font8x16[c - 0x20];
        for (int row = 0; row < FONT_H; row++) {
            int py = y + row;
            if (py < 0 || py >= (int)fb.height) continue;
            uint8_t bits = glyph[row];
            for (int col = 0; col < FONT_W; col++) {
                if (!(bits & (0x80u >> col))) continue;
                int px_x = x + col;
                if (px_x < 0 || px_x >= (int)fb.width) continue;
                fb.base[py * fb.stride + px_x] = px;
            }
        }
    }
}

/* -----------------------------------------------------------------------
 * fb_fill_rect
 * ----------------------------------------------------------------------- */
void fb_fill_rect(int x, int y, int w, int h, FbColor color)
{
    if (!fb.ready) return;
    uint32_t px = fb_color_pixel(color);
    for (int row = y; row < y + h && row < (int)fb.height; row++) {
        uint32_t *line = fb.base + (uint32_t)row * fb.stride + (uint32_t)x;
        for (int col = 0; col < w && x + col < (int)fb.width; col++) {
            line[col] = px;
        }
    }
}

void fb_blit_rgb565(int x, int y, int w, int h, int scale, const uint16_t *pixels)
{
    if (!fb.ready || !pixels || w <= 0 || h <= 0 || scale <= 0) return;
    for (int row = 0; row < h * scale; row++) {
        int py = y + row;
        if (py < 0 || py >= (int)fb.height) continue;
        uint32_t *line = fb.base + (uint32_t)py * fb.stride;
        const uint16_t *source = pixels + (row / scale) * w;
        for (int col = 0; col < w; col++) {
            int left = x + col * scale;
            int right = left + scale;
            if (left < 0) left = 0;
            if (right > (int)fb.width) right = (int)fb.width;
            uint16_t c = source[col];
            FbColor color = FB_COLOR(((c >> 11) & 31) * 255 / 31,
                                     ((c >> 5) & 63) * 255 / 63,
                                     (c & 31) * 255 / 31);
            uint32_t px = fb_color_pixel(color);
            for (int i = left; i < right; i++) line[i] = px;
        }
    }
}

/* -----------------------------------------------------------------------
 * fb_clear
 * ----------------------------------------------------------------------- */
void fb_clear(FbColor bg)
{
    if (!fb.ready) return;
    uint32_t px = fb_color_pixel(bg);
    for (uint32_t row = 0; row < fb.height; row++) {
        uint32_t *line = fb.base + row * fb.stride;
        for (uint32_t col = 0; col < fb.width; col++) {
            line[col] = px;
        }
    }
    fb.cursor_col = 0;
    fb.cursor_row = 0;
    fb.bg = bg;
}

/* -----------------------------------------------------------------------
 * fb_draw_char — render one character at pixel coordinates
 * ----------------------------------------------------------------------- */
void fb_draw_char(int px, int py, char c, FbColor fg, FbColor bg)
{
    if (!fb.ready) return;
    draw_char_scaled(px, py, c, 1, fg, bg);
}

static void draw_char_scaled(int px, int py, char c, int scale, FbColor fg, FbColor bg)
{
    int glyph_idx = (int)(unsigned char)c - 0x20;
    if (glyph_idx < 0 || glyph_idx >= 95) glyph_idx = 0;  /* space */

    const uint8_t *glyph = font8x16[glyph_idx];
    uint32_t fg_px = fb_color_pixel(fg);
    uint32_t bg_px = fb_color_pixel(bg);

    for (int row = 0; row < FONT_H * scale; row++) {
        int y = py + row;
        if (y < 0 || y >= (int)fb.height) continue;
        uint32_t *line = fb.base + (uint32_t)y * fb.stride;
        uint8_t  bits  = glyph[row / scale];
        for (int col = 0; col < FONT_W * scale; col++) {
            int x = px + col;
            if (x < 0 || x >= (int)fb.width) continue;
            line[x] = (bits & (0x80u >> (col / scale))) ? fg_px : bg_px;
        }
    }
}

/* -----------------------------------------------------------------------
 * Scroll up by one line
 * ----------------------------------------------------------------------- */
static void fb_scroll(void)
{
    if (!fb.ready) return;
    /* Move all rows up by FONT_H pixels */
    uint32_t line_bytes = fb.stride * FONT_H * sizeof(uint32_t);
    uint32_t total_lines = (uint32_t)(fb.rows - 1);
    uint8_t *dst = (uint8_t *)fb.base;
    uint8_t *src = dst + line_bytes;
    __builtin_memmove(dst, src, total_lines * line_bytes);
    /* Clear the last row */
    fb_fill_rect(0, (int)((fb.rows - 1) * FONT_H), (int)fb.width, FONT_H, fb.bg);
}

/* -----------------------------------------------------------------------
 * fb_putc
 * ----------------------------------------------------------------------- */
void fb_putc(char c)
{
    if (!fb.ready) return;

    if (c == '\n') {
        fb.cursor_col = 0;
        fb.cursor_row++;
    } else if (c == '\r') {
        fb.cursor_col = 0;
    } else if (c == '\t') {
        /* Advance to next 8-column tab stop */
        fb.cursor_col = (fb.cursor_col + 8) & ~7;
    } else if (c == '\b') {
        if (fb.cursor_col > 0) {
            fb.cursor_col--;
            fb_draw_char(fb.cursor_col * FONT_W, fb.cursor_row * FONT_H,
                         ' ', fb.fg, fb.bg);
        }
    } else if (c >= 0x20 && c < 0x7F) {
        fb_draw_char(fb.cursor_col * FONT_W, fb.cursor_row * FONT_H,
                     c, fb.fg, fb.bg);
        fb.cursor_col++;
    }

    if (fb.cursor_col >= fb.cols) {
        fb.cursor_col = 0;
        fb.cursor_row++;
    }
    if (fb.cursor_row >= fb.rows) {
        fb_scroll();
        fb.cursor_row = fb.rows - 1;
    }
}

static void (*g_fb_shown)(void);

void fb_set_shown_hook(void (*shown)(void)) { g_fb_shown = shown; }

void fb_puts(const char *s)
{
    while (*s) fb_putc(*s++);
    if (g_fb_shown && fb.ready) g_fb_shown();
}

void fb_set_colors(FbColor fg, FbColor bg)
{
    fb.fg = fg;
    fb.bg = bg;
}
