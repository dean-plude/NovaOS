#include <assert.h>
#include <stdlib.h>

#undef __unused
#undef __used
#include "../../kernel/wm/frame.h"
#include "../../kernel/wm/geometry.h"

void *GdiAlloc(size_t bytes) { return malloc(bytes); }
void *GdiAllocZero(size_t bytes) { return calloc(1, bytes); }
void GdiFree(void *memory) { free(memory); }

static void check_close_release(void)
{
    NovaWmClickState state = {
        .x = 175, .y = 14, .count = 2, .action = NOVA_WM_CLICK_CLOSE_RELEASE,
        .windows = {
            { .frame = { -30, 0, 230, 140 }, .id = 4, .style = WS_TITLEBAR | WS_CLOSEBTN,
              .flags = NOVA_WM_HIT_CLOSE_ARMED },
            { .frame = { 160, 80, 90, 100 }, .id = 5, .style = WS_TITLEBAR | WS_CLOSEBTN },
        },
    };
    NovaWmClickDecision decision;
    assert(WmDecideClientClick(&state, &decision));
    assert(decision.target == 4 && decision.action == NOVA_WM_CLICK_CLOSE_RELEASE);
    state.y = 65;   /* release onto the armed window's client */
    assert(WmDecideClientClick(&state, &decision) && !decision.target);
    state.x = -33;  /* release off every window */
    assert(WmDecideClientClick(&state, &decision) && !decision.target);
    state.x = 228;  /* release onto a different close button */
    state.y = 94;
    assert(WmDecideClientClick(&state, &decision) && !decision.target);
    state.windows[1].frame.y = 0;
    state.x = 175;  /* a front window covers the armed close button */
    state.y = 14;
    assert(WmDecideClientClick(&state, &decision) && !decision.target);
    state.windows[1].flags = NOVA_WM_HIT_CLOSE_ARMED;
    assert(!WmDecideClientClick(&state, &decision));  /* two armed windows */
    state.windows[1].flags = 0;
    state.windows[0].style = WS_TITLEBAR;
    assert(!WmDecideClientClick(&state, &decision));  /* armed window lost its close button */
    state.windows[0].flags = 0;
    assert(!WmDecideClientClick(&state, &decision));  /* no armed window */
}

static void check_theme_frame_metrics(void)
{
    GdiRect frame = RECT(100, 100, 500, 300);
    WmFrameMetrics metrics = {46, 16, 16, 16, 8, 12,
                             WM_FRAME_BUTTONS_LEFT, WM_FRAME_TITLE_CENTER, 12};
    assert(WmFrameSetMetrics(&metrics));
    GdiRect close = WmFrameButtonRect(frame, WS_OVERLAPPED, false, HT_CLOSE);
    GdiRect min = WmFrameButtonRect(frame, WS_OVERLAPPED, false, HT_MIN);
    GdiRect max = WmFrameButtonRect(frame, WS_OVERLAPPED, false, HT_MAX);
    assert(close.x == 112 && min.x == 136 && max.x == 160);
    assert(close.y == 115 && close.w == 16 && close.h == 16);
    int edges;
    assert(WmFrameHitPart(frame, WS_OVERLAPPED, false, false, close.x + 8, close.y + 8, &edges) == HT_CLOSE);
    assert(WmFrameHitPart(frame, WS_OVERLAPPED, false, false, min.x + 8, min.y + 8, &edges) == HT_MIN);
    assert(WmFrameHitPart(frame, WS_OVERLAPPED, false, false, max.x + 8, max.y + 8, &edges) == HT_MAX);
    GdiRect only_minmax = WmFrameButtonRect(frame, WS_TITLEBAR | WS_MINMAXBTN, false, HT_MIN);
    assert(only_minmax.x == 112);  /* no empty close-button slot */
    assert(WmGeometryClientFrame(WS_TITLEBAR, RECT(140, 180, 400, 200)).y == 134);
    WmFrameMetrics defaults = {WM_TITLEBAR_H, 46, 0, WM_TITLEBAR_H, 0, 0,
                               WM_FRAME_BUTTONS_RIGHT, WM_FRAME_TITLE_LEFT, 8};
    assert(WmFrameSetMetrics(&defaults));
}

int main(void)
{
    NovaWmClickState state = {
        .x = 32, .y = 60, .count = 2, .action = NOVA_WM_CLICK_RIGHT,
        .windows = {
            { .frame = { -15, 0, 200, 120 }, .id = 4, .style = WS_TITLEBAR,
              .flags = NOVA_WM_HIT_RIGHT_ENABLED },
            { .frame = { 20, 10, 110, 110 }, .id = 5, .style = WS_TITLEBAR },
        },
    };
    NovaWmClickDecision result = { .target = 9 };
    /* Native right input does not fall through a top client that opts out. */
    assert(!WmDecideClientClick(&state, &result) && result.target == 9);
    state.windows[1].flags = NOVA_WM_HIT_RIGHT_ENABLED;
    assert(WmDecideClientClick(&state, &result));
    assert(result.target == 5 && result.action == NOVA_WM_CLICK_RIGHT);
    state.x = -8;
    assert(WmDecideClientClick(&state, &result) && result.target == 4);
    state.x = 32;
    state.y = 22;   /* The front caption blocks the lower window's hit region. */
    assert(!WmDecideClientClick(&state, &result));
    state.y = 60;
    state.x = 20;
    state.windows[1].style |= WS_MINMAXBTN;
    assert(!WmDecideClientClick(&state, &result));   /* resize strip */
    state.windows[1].flags |= NOVA_WM_HIT_FIXED;
    assert(WmDecideClientClick(&state, &result) && result.target == 5);
    state.action = NOVA_WM_CLICK_CLOSE_RELEASE + 1;
    assert(!WmDecideClientClick(&state, &result));
    state.action = NOVA_WM_CLICK_LEFT;
    assert(!WmDecideClientClick(&state, &result));   /* canonical left packet */
    state.windows[1].flags = NOVA_WM_HIT_FIXED;
    state.windows[0].flags = 0;
    assert(WmDecideClientClick(&state, &result));
    assert(result.target == 5 && result.action == NOVA_WM_CLICK_LEFT);
    check_close_release();
    check_theme_frame_metrics();
    return 0;
}
