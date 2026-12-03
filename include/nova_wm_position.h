/* Private logical placement decision for a synchronous Win32 rectangle. */
#pragma once

#include "nova_wm_geometry.h"

enum { NOVA_WM_POSITION_GET = 30, NOVA_WM_POSITION_APPLY = 31 };
enum { NOVA_WM_EVENT_POSITION_PENDING = 12, NOVA_WM_EVENT_POSITION_INTENT = 13 };

typedef struct NovaWmPositionState {
    uint32_t window, style;
    uint64_t bitmap_generation;
    NovaWmGeometryRect frame, client, request;
    int32_t max_w, max_h, bitmap_w, bitmap_h;
} NovaWmPositionState;

typedef struct NovaWmPositionDecision {
    uint32_t window, reserved;
    NovaWmGeometryRect frame, client;
} NovaWmPositionDecision;

typedef struct {
    NovaWmReply header;
    NovaWmPositionState state;
} NovaWmPositionIntent;

typedef struct {
    NovaWmRequest header;
    NovaWmPositionDecision decision;
} NovaWmPositionApplyRequest;

_Static_assert(sizeof(NovaWmPositionState) == 80, "WM position state ABI");
_Static_assert(sizeof(NovaWmPositionIntent) == 112, "WM position intent ABI");
_Static_assert(sizeof(NovaWmPositionApplyRequest) == 72, "WM position decision ABI");
