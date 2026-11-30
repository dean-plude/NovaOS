#include <assert.h>
#include <stdint.h>

#undef __unused
#undef __used
#include "../../kernel/wm/position_txn.h"
#include "../../kernel/wm/geometry_txn.h"
#include "../../kernel/wm/geometry.h"

static NovaWmPositionState state(void)
{
    return (NovaWmPositionState){
        .window = 7, .style = WS_TITLEBAR | WS_CLOSEBTN | WS_BORDER | WS_SHADOW,
        .bitmap_generation = UINT64_C(0x10000200003000),
        .frame = {-11, -12, 502, 333}, .client = {-10, 20, 500, 300},
        .request = {-400, -19, 601, 0},
        .max_w = 600, .max_h = 490, .bitmap_w = 500, .bitmap_h = 300,
    };
}

static void test_placement(void)
{
    NovaWmPositionState s = state();
    NovaWmPositionDecision d;
    assert(WmPositionCanOffer(&s));
    assert(WmPositionDecide(&s, &d) && WmPositionVerifyDecision(&s, &d));
    assert(d.client.x == -400 && d.client.y == -19 && d.client.w == 600 && d.client.h == 1);
    assert(d.frame.x == -401 && d.frame.y == -51 && d.frame.w == 602 && d.frame.h == 34);

    d.reserved = 1;
    assert(!WmPositionVerifyDecision(&s, &d));
    d.reserved = 0;
    d.client.w++;
    assert(!WmPositionVerifyDecision(&s, &d));
    d.client.w--;
    d.frame.x--;
    assert(!WmPositionVerifyDecision(&s, &d));
    d.frame.x++;
    d.window++;
    assert(!WmPositionVerifyDecision(&s, &d));

    NovaWmPositionState old = s;
    assert(WmPositionSameState(&s, &old));
    s.bitmap_generation++;
    assert(!WmPositionSameState(&s, &old));
    s = old;
    s.max_w++;
    assert(!WmPositionSameState(&s, &old));
    s = old;
    s.frame.y++;
    assert(!WmPositionSameState(&s, &old));
    s = old;
    s.request = s.client;
    assert(!WmPositionCanOffer(&s));
    s.bitmap_w--;
    assert(WmPositionCanOffer(&s));
    s.bitmap_generation = 0;
    assert(!WmPositionDecide(&s, &d));
    s = state();
    s.request.x = INT32_MIN;
    assert(!WmPositionDecide(&s, &d));
    s = state();
    s.style &= ~WS_TITLEBAR;
    assert(!WmPositionDecide(&s, &d));
}

static void test_differential(void)
{
    const int sizes[] = { INT32_MIN, -100, 0, 1, 2, 127, 259, 600, INT32_MAX };
    const int coords[] = { -2191, -92, 0, 28, 771, 1527 };
    for (int scale = 1; scale <= 2; scale++) {
        for (int border = 0; border <= 1; border++) {
            for (int x = 0; x < 6; x++) {
                for (int y = 0; y < 6; y++) {
                    for (int w = 0; w < 9; w++) {
                        for (int h = 0; h < 9; h++) {
                            NovaWmPositionState s = state();
                            if (!border) s.style &= ~WS_BORDER;
                            s.request.x = (coords[x] * scale) / scale;
                            s.request.y = (coords[y] * scale) / scale;
                            s.request.w = sizes[w];
                            s.request.h = sizes[h];
                            NovaWmPositionDecision d;
                            assert(WmPositionDecide(&s, &d));
                            int cw = sizes[w] < 1 ? 1 : sizes[w] > s.max_w ? s.max_w : sizes[w];
                            int ch = sizes[h] < 1 ? 1 : sizes[h] > s.max_h ? s.max_h : sizes[h];
                            assert(d.client.x == coords[x] && d.client.y == coords[y]);
                            assert(d.client.w == cw && d.client.h == ch);
                            assert(d.frame.x == coords[x] - border && d.frame.y == coords[y] - WM_TITLEBAR_H);
                            assert(d.frame.w == cw + 2 * border && d.frame.h == ch + WM_TITLEBAR_H + border);
                        }
                    }
                }
            }
        }
    }
}

static void test_completion_lease(void)
{
    WmGeometryTxn txn = {0};
    const uint32_t session = 6;
    const uint64_t epoch = UINT64_C(0x100001234);
    assert(WmGeometryTxnBegin(&txn, session, epoch, 4, WM_POSITION_TIMEOUT_TICKS));
    uint64_t position = txn.token;
    assert(WmGeometryTxnLive(&txn, session, epoch, 5));
    assert(!WmGeometryTxnLive(&txn, session, epoch, 6));
    assert(!WmGeometryTxnLive(&txn, session + 1, epoch, 5));
    assert(!WmGeometryTxnLive(&txn, session, epoch + 1, 5));
    assert(!WmGeometryTxnBegin(&txn, session, epoch, 5, WM_GEOMETRY_TIMEOUT_TICKS));

    WmGeometryTxnClear(&txn);
    assert(!WmGeometryTxnLive(&txn, session, epoch, 5));
    assert(WmGeometryTxnBegin(&txn, session, epoch, 5, WM_GEOMETRY_TIMEOUT_TICKS));
    assert(position != txn.token);
}

int main(void)
{
    test_placement();
    test_differential();
    test_completion_lease();
    return 0;
}
