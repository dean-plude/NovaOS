/* One outstanding ordinary geometry decision, owned by the desktop lock. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_geometry.h"

#define WM_GEOMETRY_TIMEOUT_TICKS 10
#define WM_GEOMETRY_MOTION_TICKS 2

typedef struct {
    uint64_t serial, token, epoch, deadline;
    uint32_t session;
    bool notified;
    NovaWmGeometryState state;
} WmGeometryTxn;

bool WmGeometryDecide(const NovaWmGeometryState *state, NovaWmGeometryDecision *decision);
bool WmGeometryVerifyDecision(const NovaWmGeometryState *state, const NovaWmGeometryDecision *decision);
/* The one control lease also carries focus intents. */
bool WmGeometryTxnBegin(WmGeometryTxn *txn, uint32_t session, uint64_t epoch,
                        uint64_t now, uint64_t timeout);
bool WmGeometryTxnOffer(WmGeometryTxn *txn, const NovaWmGeometryState *state,
                        uint32_t session, uint64_t epoch, uint64_t now);
bool WmGeometryTxnLive(const WmGeometryTxn *txn, uint32_t session, uint64_t epoch, uint64_t now);
bool WmGeometryTxnSameState(const WmGeometryTxn *txn, uint32_t session, const NovaWmGeometryState *state);
void WmGeometryTxnClear(WmGeometryTxn *txn);
