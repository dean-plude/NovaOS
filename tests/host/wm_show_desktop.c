#include <assert.h>
#include "../../include/nova_wm_show_desktop.h"

int main(void)
{
    NovaWmShowDesktopState s = {
        .shown_count = 4,
        .shown = {{17, 2}, {30, 9}, {52, 2}, {5, 31}},
    };
    NovaWmShowDesktopDecision d;
    assert(WmShowDesktopDecide(&s, &d));
    assert(d.action == NOVA_WM_SHOW_DESKTOP_HIDE && d.count == 4);
    assert(d.ids[0] == 52 && d.ids[1] == 17 && d.ids[2] == 30 && d.ids[3] == 5);
    assert(!d.ids[4]);

    s.shown[0].id = s.shown[1].id;
    assert(!WmShowDesktopDecide(&s, &d));
    s = (NovaWmShowDesktopState){ .saved_count = 4, .saved = {52, 17, 30, 5}, .live_saved = 0x0D };
    assert(WmShowDesktopDecide(&s, &d));
    assert(d.action == NOVA_WM_SHOW_DESKTOP_RESTORE && d.count == 3);
    assert(d.ids[0] == 52 && d.ids[1] == 30 && d.ids[2] == 5 && !d.ids[3]);
    s.live_saved = 0x10;
    assert(!WmShowDesktopDecide(&s, &d));
    s.live_saved = 0;
    assert(WmShowDesktopDecide(&s, &d) && d.count == 0);
    s.saved[3] = 52;
    assert(!WmShowDesktopDecide(&s, &d));

    s = (NovaWmShowDesktopState){ .saved_count = 64, .live_saved = UINT64_C(1) << 63 };
    for (unsigned i = 0; i < 64; i++) s.saved[i] = i + 1;
    assert(WmShowDesktopDecide(&s, &d) && d.count == 1 && d.ids[0] == 64);
    return 0;
}
