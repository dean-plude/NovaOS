/* Private Win32 foreground and z-order plan. */
#pragma once

#include "nova_wm_focus.h"

enum { NOVA_WM_ACTIVATION_GET = 36, NOVA_WM_ACTIVATION_APPLY = 37 };
enum { NOVA_WM_EVENT_ACTIVATION_PENDING = 14, NOVA_WM_EVENT_ACTIVATION_INTENT = 15 };
enum { NOVA_WM_ACTIVATION_SHOW = 1 };
/* Intent-only flags identifying the target's pre-activation visibility. */
#define NOVA_WM_ACTIVATION_HIDDEN_TARGET  UINT32_C(0x80000000)
#define NOVA_WM_ACTIVATION_RESTORE_TARGET UINT32_C(0x40000000)

typedef struct {
    uint32_t target, active;
    int32_t next_z;
    uint32_t count;
    NovaWmFocusSlot slots[NOVA_WM_FOCUS_MAX_SLOTS];
} NovaWmActivationState;

typedef struct {
    uint32_t window, flags;
} NovaWmActivationRaise;

typedef struct {
    uint32_t target, count;
    int32_t next_z;
    uint32_t reserved;
    NovaWmActivationRaise raises[NOVA_WM_FOCUS_MAX_SLOTS];
} NovaWmActivationDecision;

typedef struct {
    NovaWmReply header;
    NovaWmActivationState state;
} NovaWmActivationIntent;

typedef struct {
    NovaWmRequest header;
    NovaWmActivationDecision decision;
} NovaWmActivationApplyRequest;

_Static_assert(sizeof(NovaWmActivationState) == 1040, "WM activation state ABI");
_Static_assert(sizeof(NovaWmActivationDecision) == 528, "WM activation plan ABI");
_Static_assert(sizeof(NovaWmActivationIntent) == 1072, "WM activation intent ABI");
_Static_assert(sizeof(NovaWmActivationApplyRequest) == 560, "WM activation request ABI");
