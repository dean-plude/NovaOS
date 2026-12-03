/* Private button hit-test transaction for ordinary client windows. */
#pragma once

#include <stdbool.h>
#include "nova_wm_geometry.h"

enum { NOVA_WM_CLICK_GET = 64, NOVA_WM_CLICK_APPLY = 65 };
enum { NOVA_WM_EVENT_CLICK_PENDING = 23, NOVA_WM_EVENT_CLICK_INTENT = 24 };
/* A left press retains the zero word used by existing peers. */
enum { NOVA_WM_CLICK_LEFT, NOVA_WM_CLICK_RIGHT, NOVA_WM_CLICK_CLOSE_RELEASE };
enum {
    NOVA_WM_HIT_FIXED = 1u, NOVA_WM_HIT_MAXIMIZED = 2u,
    NOVA_WM_HIT_RIGHT_ENABLED = 4u, NOVA_WM_HIT_CLOSE_ARMED = 8u,
};

#define NOVA_WM_HIT_MAX_WINDOWS 64

typedef struct {
    NovaWmGeometryRect frame;
    uint32_t id, style, flags, reserved;
} NovaWmHitWindow;

typedef struct NovaWmClickState {
    int32_t x, y;
    uint32_t count, action;
    NovaWmHitWindow windows[NOVA_WM_HIT_MAX_WINDOWS]; /* ascending paint order */
} NovaWmClickState;

typedef struct NovaWmClickDecision {
    uint32_t target, action; /* close release may resolve to zero (cancel) */
} NovaWmClickDecision;

typedef struct {
    NovaWmReply header;
    NovaWmClickState state;
} NovaWmClickIntent;

typedef struct {
    NovaWmRequest header;
    NovaWmClickDecision decision;
} NovaWmClickApplyRequest;

_Static_assert(sizeof(NovaWmClickIntent) == 2096, "WM click intent ABI");
_Static_assert(sizeof(NovaWmClickApplyRequest) == 40, "WM click decision ABI");

bool WmDecideClientClick(const NovaWmClickState *state, NovaWmClickDecision *decision);
