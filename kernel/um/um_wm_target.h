/* Staging and copying for the WM's native software target. */
#pragma once

#include "../include/types.h"
#include "../../include/nova_wm_target.h"

typedef struct {
    NovaWmTargetMode mode;
    NovaWmTargetDamage damage;
    UINT32 *pixels;               /* owned tight scratch, just the damaged region */
} UmWmTargetFrame;

/* The broker holds DesktopLock while capturing the current one-head target. */
bool UmWmTargetSnapshot(NovaWmTargetMode *mode);

/* Under DesktopLock, capture the unified raster across the GDI monitors.
 * This checks geometry and storage. The broker owns output eligibility. */
bool UmWmTargetSnapshotVirtual(NovaWmTargetMode *mode);

/* Under DesktopLock, check the software output profile and snapshot the
 * target. The broker separately owns scene authority and generations. */
bool UmWmTargetSnapshotEligible(NovaWmTargetMode *mode);

/* Copy from the calling process with the desktop lock released. The source
 * spans exactly stride_bytes * height. The caller keeps its pixels stable
 * through submission. Initialize frame to zero before its first use. */
NTSTATUS UmWmTargetStage(const NovaWmTargetMode *mode, const NovaWmTargetDamage *damage,
                        UINT64 source, UINT64 source_bytes, UmWmTargetFrame *frame);

/* The broker holds DesktopLock and has revalidated authority and generations.
 * Copy the frame into the live back buffer and set bounds for the broker's
 * subsequent overlay and present. */
bool UmWmTargetApply(const UmWmTargetFrame *frame);

/* Release a staged frame, including when the broker rejected the submission. */
void UmWmTargetDiscard(UmWmTargetFrame *frame);
