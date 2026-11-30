# Ring 3 software output eligibility

`UmWmTargetSnapshotVirtual` describes the unified GDI back buffer under
`DesktopLock`. Its signed origin and dimensions describe the full virtual
raster at the largest monitor scale. The physical primary dimensions are
separate metadata. Staging uses the virtual stride and translates signed
logical damage into device rows. Apply compares the live descriptor again
under the lock. The mode and damage ABI and the 32 MiB byte limit stay the
same. The scene broker calls `UmWmTargetSnapshotEligible` under the
desktop lock. The 32×32 diagnostic grant continues to require one head.
`UmWmTargetSnapshotEligible` is the combined one-head or two-head check
for the broker to call under `DesktopLock` when it adopts this profile.

## First two-head lease

Limit the first two-head software profile to a QEMU standard VGA primary
and one QEMU secondary-vga head using disjoint Bochs DISPI framebuffers.
Both heads use native BGRX, have a valid scanout allocation and have no
VirtIO 3D presenter. Support a primary with one page or with its existing
two-page flip. The secondary uses its existing single page.

A QEMU replay on macOS used a 1280×800 primary at 1× with page flipping
and a 2560×1600 secondary at 2× above it. The Ring 3 lease described
a 2560×3200 raster at 2×. The serial log acknowledged two Win32 windows,
one per head. The QMP screenshots matched the legacy image in both heads
outside the primary clock fields. The replay moved the secondary from
the right to `(0, -800)` and confirmed a new display generation.

The primary starts at logical `(0, 0)`. For primary size `(w0, h0)` and
secondary size `(w1, h1)`, allow these placements:

| Secondary placement | Required size | Secondary origin |
| --- | --- | --- |
| Left | `h1 == h0` | `(-w1, 0)` |
| Right | `h1 == h0` | `(w0, 0)` |
| Above | `w1 == w0` | `(0, -h1)` |
| Below | `w1 == w0` | `(0, h0)` |

These arrangements cover the virtual rectangle exactly. The shell paints
the background per monitor, so a gap could expose old back-buffer pixels
through the saved background when a GDI allocation survives relayout. A
gap, overlap, corner-only contact or extra head keeps the software lease
ineligible. A 2560×1600 head at 2× and a 1280×800 head at 1× each occupy
1280×800 logical pixels. Their combined raster is 32,768,000 bytes in
either orientation, within the limit. Each head's native dimensions must
equal its logical dimensions multiplied by its own raster scale. Use
`GdiMonitorScale` for that scale. `GdiMonitorDpi` reports application DPI.

## Driver checks and presentation

`DisplayHeadMode` exposes each head’s native dimensions. `fb_get_raw`
reports the primary pitch and pixel format, and `DisplayHeadSurface` reports
the secondary pitch. The HAL's `DisplayCanTestWmVirtualGrant` checks the
driver kind, DISPI identity, mapped video-memory lengths and physical
addresses. It requires each pitch to cover the native width, the complete
scanout pages to fit their mappings, and the physical apertures to be
disjoint. The primary's active pages must also fit the kernel physical
mapping. The broker calls `UmWmTargetSnapshotEligible` for that eligibility
and validated GDI geometry in one step.

Reuse `GdiPresent` for clipping per monitor, including the 2×2 average on a
1× head under a 2× raster. `DisplayHeadDamage` reports native rectangles.
On these Bochs heads it needs no driver flush. Its GUI hook and the flip
hook cannot obtain a GPU screen without VirtIO 3D. Keep cursor hide,
paint and primary flip in the existing broker order. Both displays use the
same staged kernel back buffer, with independent hardware scanout pacing.

Modeset, topology, active driver, power and secure desktop transitions
must revoke the generation before the next grant. Recheck both topology
and raster metadata at publish time. Equal raster bounds can describe
different monitor layouts, so the mode descriptor alone is insufficient.
