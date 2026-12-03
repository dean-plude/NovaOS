#pragma once

#include <stdbool.h>
#include "../../include/nova_wm.h"

/* The broker checks live kernel enrollment and session before this gate.
 * The old epoch serves only to identify the control WAIT across consent. */
typedef struct {
    uint64_t retired_epoch;
    bool parked, challenge_delivered;
} WmConsentRole;

typedef enum {
    WM_CONSENT_NORMAL,
    WM_CONSENT_DENY,
    WM_CONSENT_PARK,
    WM_CONSENT_CHALLENGE,
    WM_CONSENT_ACCEPT,
} WmConsentAccess;

static inline void WmConsentRolePark(WmConsentRole *role, uint64_t current_epoch)
{
    if (!role->retired_epoch) role->retired_epoch = current_epoch;
    role->parked = true;
    role->challenge_delivered = false;
}

static inline WmConsentAccess WmConsentRoleAccess(const WmConsentRole *role, bool protected,
                                                 uint64_t epoch, const NovaWmRequest *request)
{
    if (!role->retired_epoch)
        return protected ? WM_CONSENT_DENY : WM_CONSENT_NORMAL;
    if (request->operation == NOVA_WM_WAIT && request->epoch == role->retired_epoch)
        return role->parked || protected ? WM_CONSENT_PARK : WM_CONSENT_CHALLENGE;
    if (!role->parked && !protected && role->challenge_delivered &&
        request->operation == NOVA_WM_ACK && request->epoch == epoch && request->sequence == epoch)
        return WM_CONSENT_ACCEPT;
    return WM_CONSENT_DENY;
}
