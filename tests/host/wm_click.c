#include <assert.h>
#include <stdlib.h>

#undef __unused
#undef __used
#include "../../kernel/wm/frame.h"

void *GdiAlloc(size_t bytes) { return malloc(bytes); }
void *GdiAllocZero(size_t bytes) { return calloc(1, bytes); }
void GdiFree(void *memory) { free(memory); }

int main(void)
{
    NovaWmClickState state = {
        .x = 32, .y = 60, .count = 2, .button = NOVA_WM_CLICK_RIGHT,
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
    assert(result.target == 5 && result.button == NOVA_WM_CLICK_RIGHT);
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
    state.button = NOVA_WM_CLICK_RIGHT + 1;
    assert(!WmDecideClientClick(&state, &result));
    state.button = NOVA_WM_CLICK_LEFT;
    assert(!WmDecideClientClick(&state, &result));   /* canonical left packet */
    state.windows[1].flags = NOVA_WM_HIT_FIXED;
    state.windows[0].flags = 0;
    assert(WmDecideClientClick(&state, &result));
    assert(result.target == 5 && result.button == NOVA_WM_CLICK_LEFT);
    return 0;
}
