/* Geometry and drawing shared by the window frame and its hit test. */
#pragma once

#include "../gdi/gdi.h"
#include "../../include/nova_wm_click.h"

#define WM_TITLEBAR_H    32
#define WM_TITLE_ICON_SIDE 16

/* Window styles */
#define WS_TITLEBAR   (1u << 0)   /* title bar (drag handle) */
#define WS_CLOSEBTN   (1u << 1)   /* close button */
#define WS_MINMAXBTN  (1u << 2)   /* minimize / maximize buttons */
#define WS_BORDER     (1u << 3)   /* 1px border */
#define WS_SHADOW     (1u << 4)   /* drop shadow */
#define WS_TOOLWINDOW (WS_TITLEBAR | WS_CLOSEBTN | WS_BORDER | WS_SHADOW)
#define WS_OVERLAPPED (WS_TITLEBAR | WS_CLOSEBTN | WS_MINMAXBTN | WS_BORDER | WS_SHADOW)

enum { HT_NONE, HT_CLIENT, HT_CAPTION, HT_MIN, HT_MAX, HT_CLOSE, HT_RESIZE };

typedef struct {
    int32_t caption_height;
    int32_t button_width, close_button_width, button_height, button_gap, button_inset;
    int32_t button_side, title_alignment, corner_radius;
} WmFrameMetrics;

enum { WM_FRAME_BUTTONS_RIGHT = 0, WM_FRAME_BUTTONS_LEFT = 1 };
enum { WM_FRAME_TITLE_LEFT = 0, WM_FRAME_TITLE_CENTER = 1 };

typedef struct {
    GdiRect rect;
    const char *title;
    UINT32 style;
    GdiColor accent, client_bg;
    bool active, acrylic, maximized, fixed_size, popup;
    int hover;
    bool caption_pressed;
    WmFrameMetrics metrics;
} WmFrame;

typedef bool (*WmDrawFrameIcon)(void *context, int x, int y, int size);

bool WmFrameHasButton(UINT32 style, bool fixed_size, int part);
WmFrameMetrics WmFrameGetMetrics(void);
int WmFrameCaptionHeight(void);
bool WmFrameSetMetrics(const WmFrameMetrics *metrics);
GdiRect WmFrameButtonRectWithMetrics(GdiRect rect, UINT32 style, bool fixed_size,
                                     int part, const WmFrameMetrics *metrics);
GdiRect WmFrameButtonRect(GdiRect rect, UINT32 style, bool fixed_size, int part);
GdiRect WmFrameHitBounds(GdiRect frame, UINT32 style, bool fixed_size, bool maximized);
int WmFrameHitPart(GdiRect frame, UINT32 style, bool fixed_size, bool maximized, int x, int y, int *edges);
int WmFrameHitPartWithMetrics(GdiRect frame, UINT32 style, bool fixed_size, bool maximized,
                              int x, int y, int *edges, const WmFrameMetrics *metrics);
void WmDrawSnapPreview(GdiRect preview);
typedef struct {
    bool (*caption)(void *context, const WmFrame *frame, GdiRect strip, GdiRect text);
    bool (*button)(void *context, const WmFrame *frame, int part, GdiRect bounds);
    bool (*border)(void *context, const WmFrame *frame);
} WmFramePainter;

void WmDrawFrame(const WmFrame *frame, WmDrawFrameIcon icon, void *context);
void WmDrawFrameWithPainter(const WmFrame *frame, WmDrawFrameIcon icon, void *icon_context,
                            const WmFramePainter *painter, void *paint_context);

void WmDrawWindowGlyph(int x, int y, int size, GdiColor color);
/* App tile with the window glyph, used for programs without a title icon. */
void WmDrawProgramIconTile(int x, int y, int size, GdiColor tint);
