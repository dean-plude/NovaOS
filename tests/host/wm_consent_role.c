#include <assert.h>
#include "../../kernel/um/wm_consent_role.h"

static WmConsentAccess access(const WmConsentRole *role, bool protected, uint64_t current,
                              unsigned operation, uint64_t epoch, uint64_t sequence)
{
    NovaWmRequest request = { .operation = operation, .epoch = epoch, .sequence = sequence };
    return WmConsentRoleAccess(role, protected, current, &request);
}

int main(void)
{
    const uint64_t old = 40, fresh = 41, repeated = 42;
    WmConsentRole role = {0};
    assert(access(&role, false, old, NOVA_WM_WAIT, old, 0) == WM_CONSENT_NORMAL);
    assert(access(&role, true, old, NOVA_WM_WAIT, old, 0) == WM_CONSENT_DENY);

    WmConsentRolePark(&role, old);
    assert(access(&role, true, fresh, NOVA_WM_WAIT, old, 0) == WM_CONSENT_PARK);
    assert(access(&role, false, fresh, NOVA_WM_WAIT, old, 0) == WM_CONSENT_PARK);
    assert(access(&role, true, fresh, NOVA_WM_WAIT, fresh, 0) == WM_CONSENT_DENY);
    for (unsigned op = 1; op <= 64; ++op) {
        if (op == NOVA_WM_WAIT) continue;
        assert(access(&role, true, fresh, op, old, 0) == WM_CONSENT_DENY);
        assert(access(&role, true, fresh, op, fresh, fresh) == WM_CONSENT_DENY);
    }

    role.parked = false;
    assert(access(&role, false, fresh, NOVA_WM_WAIT, old, 0) == WM_CONSENT_CHALLENGE);
    assert(access(&role, false, fresh, NOVA_WM_ACK, fresh, fresh) == WM_CONSENT_DENY);
    role.challenge_delivered = true;
    assert(access(&role, false, fresh, NOVA_WM_REGISTER, 0, 0) == WM_CONSENT_DENY);
    assert(access(&role, false, fresh, NOVA_WM_SCENE_QUERY, fresh, 0) == WM_CONSENT_DENY);
    assert(access(&role, false, fresh, NOVA_WM_ACK, old, fresh) == WM_CONSENT_DENY);
    assert(access(&role, false, fresh, NOVA_WM_ACK, fresh, old) == WM_CONSENT_DENY);
    assert(access(&role, false, fresh, NOVA_WM_ACK, fresh, fresh) == WM_CONSENT_ACCEPT);

    /* Another prompt can arrive after delivery and before acknowledgment. */
    WmConsentRolePark(&role, fresh);
    assert(access(&role, true, repeated, NOVA_WM_WAIT, old, 0) == WM_CONSENT_PARK);
    assert(access(&role, true, repeated, NOVA_WM_ACK, fresh, fresh) == WM_CONSENT_DENY);
    role.parked = false;
    assert(access(&role, false, repeated, NOVA_WM_WAIT, old, 0) == WM_CONSENT_CHALLENGE);
    assert(access(&role, false, repeated, NOVA_WM_ACK, repeated, repeated) == WM_CONSENT_DENY);
    role.challenge_delivered = true;
    assert(access(&role, false, repeated, NOVA_WM_ACK, fresh, fresh) == WM_CONSENT_DENY);
    assert(access(&role, false, repeated, NOVA_WM_ACK, repeated, repeated) == WM_CONSENT_ACCEPT);

    role = (WmConsentRole){0};
    assert(access(&role, false, repeated, NOVA_WM_SCENE_QUERY, repeated, 0) == WM_CONSENT_NORMAL);
    return 0;
}
