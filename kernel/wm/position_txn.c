#include "position_txn.h"
#include "geometry.h"

static bool bounded(int32_t n)
{
    return n >= -INT32_MAX / 4 && n <= INT32_MAX / 4;
}

static bool valid_rect(NovaWmGeometryRect r)
{
    return bounded(r.x) && bounded(r.y) && r.w > 0 && r.h > 0 && bounded(r.w) && bounded(r.h);
}

static bool same_rect(NovaWmGeometryRect a, NovaWmGeometryRect b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static bool valid_state(const NovaWmPositionState *s)
{
    return s->window && s->window <= INT32_MAX && s->bitmap_generation &&
           (s->style & WS_TITLEBAR) &&
           !(s->style & ~(WS_TITLEBAR | WS_CLOSEBTN | WS_MINMAXBTN | WS_BORDER | WS_SHADOW)) &&
           valid_rect(s->frame) && valid_rect(s->client) && bounded(s->request.x) && bounded(s->request.y) &&
           s->max_w > 0 && s->max_h > 0 && bounded(s->max_w) && bounded(s->max_h) &&
           s->bitmap_w > 0 && s->bitmap_w <= s->max_w && s->bitmap_h > 0 && s->bitmap_h <= s->max_h;
}

bool WmPositionCanOffer(const NovaWmPositionState *s)
{
    if (!valid_state(s)) return false;
    int width = WmGeometryClientExtent(s->request.w, s->max_w);
    int height = WmGeometryClientExtent(s->request.h, s->max_h);
    return s->request.x != s->client.x || s->request.y != s->client.y ||
           width != s->client.w || height != s->client.h ||
           width != s->bitmap_w || height != s->bitmap_h;
}

bool WmPositionDecide(const NovaWmPositionState *s, NovaWmPositionDecision *d)
{
    if (!valid_state(s)) return false;
    GdiRect client = RECT(s->request.x, s->request.y,
                          WmGeometryClientExtent(s->request.w, s->max_w),
                          WmGeometryClientExtent(s->request.h, s->max_h));
    GdiRect frame = WmGeometryClientFrame(s->style, client);
    *d = (NovaWmPositionDecision){
        .window = s->window,
        .frame = { frame.x, frame.y, frame.w, frame.h },
        .client = { client.x, client.y, client.w, client.h },
    };
    return true;
}

bool WmPositionVerifyDecision(const NovaWmPositionState *s, const NovaWmPositionDecision *d)
{
    NovaWmPositionDecision expected;
    return WmPositionDecide(s, &expected) && !d->reserved && d->window == expected.window &&
           same_rect(d->frame, expected.frame) && same_rect(d->client, expected.client);
}

bool WmPositionSameState(const NovaWmPositionState *a, const NovaWmPositionState *b)
{
    /* The fixed-width wire state has no padding. */
    return !__builtin_memcmp(a, b, sizeof(*a));
}
