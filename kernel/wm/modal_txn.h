#pragma once

#include "../../include/nova_wm_modal.h"
#include "geometry_txn.h"

bool WmModalDecide(const NovaWmModalState *state, NovaWmModalDecision *decision);

/* Desktop lock held. A valid current decision consumes the shared lease. */
bool WmModalTxnAccept(WmGeometryTxn *txn, uint32_t session, uint64_t epoch,
                      uint64_t token, uint64_t now, const NovaWmModalState *offered,
                      const NovaWmModalState *current, const NovaWmModalDecision *decision);
