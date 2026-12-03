#include "../../include/nova_wm_show_desktop.h"

bool WmShowDesktopDecide(const NovaWmShowDesktopState *s, NovaWmShowDesktopDecision *out)
{
    if (s->shown_count > NOVA_WM_FOCUS_MAX_SLOTS || s->saved_count > NOVA_WM_FOCUS_MAX_SLOTS ||
        (s->shown_count && s->saved_count) ||
        (s->saved_count < 64 && (s->live_saved >> s->saved_count)))
        return false;

    NovaWmShowDesktopDecision decision = { .action = NOVA_WM_SHOW_DESKTOP_RESTORE };
    if (s->shown_count) {
        unsigned stack[NOVA_WM_FOCUS_MAX_SLOTS];
        decision.action = NOVA_WM_SHOW_DESKTOP_HIDE;
        decision.count = s->shown_count;
        for (unsigned i = 0; i < s->shown_count; i++) {
            NovaWmDesktopWindow w = s->shown[i];
            if (!w.id || w.id > INT32_MAX) return false;
            for (unsigned j = 0; j < i; j++)
                if (s->shown[j].id == w.id) return false;
            unsigned slot = i;
            /* Native traversal reverses its descending stable slot sort. */
            while (slot && s->shown[stack[slot - 1]].z >= w.z) {
                stack[slot] = stack[slot - 1];
                slot--;
            }
            stack[slot] = i;
        }
        for (unsigned i = 0; i < decision.count; i++)
            decision.ids[i] = s->shown[stack[i]].id;
    } else {
        if (!s->saved_count) return false;
        for (unsigned i = 0; i < s->saved_count; i++) {
            uint32_t id = s->saved[i];
            if (!id || id > INT32_MAX) return false;
            for (unsigned j = 0; j < i; j++)
                if (s->saved[j] == id) return false;
            if (s->live_saved & (UINT64_C(1) << i))
                decision.ids[decision.count++] = id;
        }
    }
    *out = decision;
    return true;
}
