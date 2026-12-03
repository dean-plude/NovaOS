/* Private explicit pointer capture transaction. */
#pragma once

#include <stdbool.h>
#include "nova_wm.h"

enum { NOVA_WM_CAPTURE_GET = 60, NOVA_WM_CAPTURE_APPLY = 61 };
enum { NOVA_WM_EVENT_CAPTURE_PENDING = 21, NOVA_WM_EVENT_CAPTURE_INTENT = 22 };

typedef struct NovaWmCaptureState {
    uint32_t source, previous, acquire, reserved;
} NovaWmCaptureState;

typedef struct NovaWmCaptureDecision {
    uint32_t source, target;
} NovaWmCaptureDecision;

typedef struct {
    NovaWmReply header;
    NovaWmCaptureState state;
} NovaWmCaptureIntent;

typedef struct {
    NovaWmRequest header;
    NovaWmCaptureDecision decision;
} NovaWmCaptureApplyRequest;

_Static_assert(sizeof(NovaWmCaptureIntent) == 48, "WM capture intent ABI");
_Static_assert(sizeof(NovaWmCaptureApplyRequest) == 40, "WM capture decision ABI");

static inline bool WmCaptureDecide(const NovaWmCaptureState *s, NovaWmCaptureDecision *d)
{
    if (!s->source || s->acquire > 1 || s->reserved) return false;
    *d = (NovaWmCaptureDecision){
        .source = s->source,
        .target = s->acquire ? s->source : s->previous == s->source ? 0 : s->previous,
    };
    return true;
}
