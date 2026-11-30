# M9 — Compositor Performance, Shared Surfaces & Frame Scheduling

Status: in progress. This document records observed source behavior and verified
work only; it is not a completion claim for M9.

## Baseline and scope

Implementation branch: `performance/wm-ring3`, based on local HEAD
`8048b5b5` (the checkout was already two commits ahead of `origin/main`). The
user's pre-existing worktree edits were preserved. No reproducible frame-time,
damage-to-present, or memory baseline has been collected yet, so M9.0 remains
NO-GO and no before/after performance claim is made.

The software scene path currently reads client pixels with repeated
`NOVA_WM_COPY_SURFACE` requests, capped at 64 KiB each. `surface_ctl()` allocates
and frees a temporary kernel buffer for each request. The compositor allocates
its output image with `malloc()` when the target size changes and submits its
address for kernel staging. The main loop waits for 20 ms while the scene path
is enabled. Dirty damage is represented by one rectangle. These are source
observations, not runtime measurements.

## Patchsets and gates

| Sub-milestone | Work recorded | Gate |
| --- | --- | --- |
| M9.0 Instrumentation | Added aggregate surface-copy calls, bytes, scratch allocations, successful deliveries, and failures to `DisplayStatAdd()`. New `NtNovaGpuCtl(17)` reads the extended array with an exact length; opcode 14 retains its original eight-counter ABI. | Partial: counters are source-level only. NO-GO until reproducible median/p95/p99, memory, and damage-to-present latency are collected. |
| M9.1 Theme quick wins | Reuse the pre-existing single-entry HTHEME cache keyed by theme generation and DPI; retain monotonically growing DIB dimensions and now validate the actual combined allocation against the existing 16 Mi-pixel cap. | Partial: source-level fix only; no runtime warm-up or visual-parity verification yet. |
| M9.2 Copy scratch | One bounded scratch buffer is lazily allocated and reused for serialized surface-copy requests. | Partial: code review only; the buffer is kernel-lifetime because compositor teardown is outside the desktop lock. |
| M9.3 Shared surfaces | Fixed `um_map_frames_view()` callback ownership and added permission ceilings to RO frame views: `NtProtectVirtualMemory` cannot add write access, and `um_write()` rejects kernel-mediated writes to them. | NO-GO: current GUI bitmap pages are private lazy-committed pages. Kernel-owned backing and broker leases remain unimplemented; runtime security coverage is still required. |
| M9.4 Content serial | Added `content_serial` to the versioned surface descriptor; `CTL_PRESENT` and successful front-buffer `CTL_XBLIT` writes advance it. | Partial: GPU fallback and other producer mutation paths still need audit; cache invalidation and damage association are not implemented. |
| M9.5 Shared output | Not implemented. | NO-GO pending safe output buffer ownership, sealing, and buffer age tracking. |
| M9.6 Event scheduling | Added a coalesced `SCENE_DIRTY` wake on scene invalidation, reports each dirty generation once, and changed the compositor wait from 20 ms to the one-second protocol maximum. | Partial: the one-second timeout remains to detect theme changes because theme publication has no explicit compositor notification; no QEMU idle/wakeup or stress verification yet. |
| M9.7–M9.11 | Not implemented. | NO-GO pending measured M9.0 results and correct scene/output contracts. |

## M9.3 audit findings

- The surface descriptor now distinguishes backing generation from content
  serial. Protocol version 2 still has no acquire/map/lease opcodes.
- GUI bitmap storage uses ordinary `um_commit()` pages. Resize/decommit can
  release those frames, so mapping producer PTE frames into the compositor
  would not establish safe ownership.
- `um_map_frames_view()` now consumes its release callback context exactly
  once on every return path, including validation and allocation failures.
  The D3DKMT callers were audited for this ownership transfer.
- RO `um_map_frames_view()` mappings now carry an immutable permission ceiling.
  `NtProtectVirtualMemory` rejects writable and write-copy protections, and
  the kernel `um_write()` path used by `NtWriteVirtualMemory` rejects writes
  into those views, including writes targeting the current process.
- The renderer's existing copy path preserves tight stride and the special
  1× source on a 2× raster with negative virtual origins. Any replacement must
  preserve both behaviors and legacy publication semantics.

These are blocking safety prerequisites, not reasons to alias the existing
private pages. The legacy copy backend remains the fallback.

## Validation and limitations

Host validation: 27 `test_wm_*.py` tests passed; `test_gdi_raster.py`,
`test_wm_surface_protocol.py`, and `test_wm_client_surface.py` passed;
the four `test_msstyles.py` tests passed, with the fixture-dependent test skipped because
`NOVA_MSSTYLES_FIXTURE` was not set. A build was attempted with the existing
`build/m8/image` configuration and failed in the pre-existing uncommitted
`tools/kmdf/inc/telemetry/MicrosoftTelemetry.h` self-include (recursive
`weakreference.h` inclusion); it did not reach a meaningful full-image
validation. The M9.0 and callback ownership units, plus the RO view enforcement
changes in `um.c`, `um_thread.c`, and `um_syscall.c`, passed direct syntax-only
compilation with the configured Nova ELF compiler; `git diff --check` passed.
No QEMU boot,
pixel-reference comparison, x86/x64 runtime
matrix, fault injection, or performance sampling has been completed for this
branch. Those results remain open. The first implementation blocks are deliberately narrow;
the shared-surface, output-pool, event scheduling, regional damage, occlusion,
backdrop dependencies, VirGL partial composition, and SIMD gates remain open.
