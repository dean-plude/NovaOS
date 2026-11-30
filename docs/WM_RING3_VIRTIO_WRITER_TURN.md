# VirtIO scanout writer turns

The scene-test build contains a dormant arbiter for one owned RAM-backed
VirtIO output. Production code has no call to `UmScanoutArm`. Direct arming requires
an off-screen GDI raster, a usable producer queue on the same adapter and
a desktop without a live legacy overlay. The arbiter pins the allocation
and tracks its binding, queue epoch and GUI window backing generation.
A drain result from an old queue or binding leaves both writers closed.
[Arbiter](../kernel/um/um_scanout_turn.c)

A direct turn admits a single ordinary GUI owner. CPU repaint or cursor
requests and GPU stop or owner teardown close direct submission first.
The drain worker captures the frontier under the desktop lock, then
polls it with the lock released. A verified failed GPU operation retires
its writes and still requires software repaint. A timeout or an
unverified result keeps the output closed and pinned. The worker tells
user32 to invalidate the surviving window's full client, which schedules
its ordinary `WM_PAINT`. A full `CTL_PRESENT` from the
same owner and surface, with a ticket sampled after that request,
permits software writes. Window teardown needs no bitmap. A new GPU turn
requires a confirmed full software frame.
[GUI hooks](../kernel/um/um_gui.c)

The WM checks permission before consuming damage or changing cursor
save-under state. GDI checks before copying scanout or storing cursor
pixels. Overlay restoration stays disabled during an armed turn, so a
post-copy damage hook cannot enter the direct writer path. The legacy
notification worker also avoids touching or flushing an armed output.
[GDI writes](../kernel/gdi/gdi.c) · [WM pre-write checks](../kernel/wm/wm.c)

The armed software path coalesces screen and cursor damage under the
desktop lock. A worker verifies the 2D upload outside that lock and admits
the next direct writer after full software damage has been acknowledged.
The armed direct path accepts an unbacked typed texture at 1:1 scale on
the same adapter. It requires an existing live virgl producer context and
verified source and target attachments. It publishes the draw before the
GUI call returns to preserve source submission order. The worker verifies
that fence before posting the RAM write, verifies the RAM write before 2D
upload, and excludes both writers until delivery or a verified failure.
A stopped direct writer drains issued work before asking for software
paint. An unavailable source, busy queue or unsupported frame uses the
existing GDI fallback. [VirtIO queue](../kernel/drivers/virtio_gpu.c)

## Software upload diagnostic

Build with `-DNOVA_WM_SCANOUT_DIAG=ON` as a standalone profile. It is off
by default and cannot be combined with the WM role, display or scene
experiments. The diagnostic requires one active display backed by the
owned BGRX VirtIO primary and a normal signed-in session. The device may
advertise additional outputs. The CPU-only profile uses the native
Homebrew QEMU device configuration
`-vga none -device virtio-vga,id=gpu,max_outputs=2,xres=1920,yres=1080`.
Keep one connected head. Direct GPU presentation stays off in this build.

The first locked full software frame must earn exact transfer and flush
acknowledgements from the existing synchronous path. The diagnostic arms
once at the end of that compose, after cursor work, and invalidates the
full background to exercise asynchronous upload. Serial lines beginning
with `[WM SCANOUT DIAG]` record arming, the first full 2D seal and
delivery, and protected quiesce. Match the sealed and delivered serial
for the same frame, check the rendered head via QMP, then issue Win+L and
check for quiesce completion before the lock screen. Driver delivery
acknowledgements certify command completion. QMP pixels establish the
visible result independently.

## Synchronous Ring 3 scenes on VirtIO 2D

The scene experiment can use the same single active BGRX RAM primary
with the diagnostic disabled. The broker snapshots the allocation,
binding and device queue epoch before copying the peer frame. The GDI
rechecks that identity before writing the primary and submitting the
actual copied damage rectangle. The driver sends its synchronous 2D
transfer and waits for the exact positive fenced reply before issuing
the flush. The broker acknowledges the scene only after the second
matching reply. A failed upload excludes the failed binding from the
scene path and requests a full native redraw.

Run `python3 tests/tools/wm_scene.py capture ring3 IMAGE OUTPUT --virtio-2d`
with the scene build and repeat with a native image and `legacy` as the
presenter for comparison. The replay checks full and partial
`[WM VIRTIO]` receipts, two real Win32 clients, and the visible repaint.
The mapped test grant uses the existing Bochs profile. Direct or 3D
outputs and the asynchronous diagnostic are excluded from this scene
path.

## Lifecycle handoff

Hotplug, Win+L, user switching, sign-out and UAC retain their pending
requests while the worker retires direct writes and 2D uploads. The
requesting path consumes the handoff under the desktop lock. Pending
protected transitions stop input delivery and release the Ring 3 WM role.
They skip ordinary bitmap recovery so a stale application cannot hold up
entry. A synchronous modeset or sleep request can report busy before any
mutation. Sleep checks again before a raw S0 clear or S3 reset. During a
verified handoff the arbiter clears the strict overlay, releases its RAM
pin and queues a legacy redraw.
[Desktop lifecycle](../kernel/wm/desktop.c) · [Display mode and hotplug](../kernel/hal/display.c) · [Sleep](../kernel/ke/sleep.c)

Arming requires the framebuffer console to have been disabled. The
boot-to-desktop console switch serializes with existing console writes
under the print lock. The current callers only disable it. Any new path
that re-enables the framebuffer console must obtain display ownership.
[Console output](../kernel/ke/printf.c)

## Observing recovery

The driver records the old output binding, allocation, queue epoch and
issued frontier only after the device acknowledges status zero. The
observer also requires the same RAM allocation on the same output with
a fresh binding and header-only acknowledgements for resource creation,
backing attach, scanout selection, initial transfer and flush. An
observed epoch change, a regular modeset, a failed reset or a partial
restore keeps the turn closed. A matching proof lets the lifecycle
request release the old pin and commit under the desktop lock.
[Driver proof](../kernel/drivers/virtio_reset_proof.h) · [Arbiter recovery](../kernel/um/um_scanout_turn.c)

The existing runtime reset occurs in `VgpuResume` after S3. Its caller
passes through the sleep barrier first, so it cannot recover an already
failed armed turn. Initial probe resets only a fresh unpublished device.
There is no existing unlocked live-device reset to reuse. A future
recovery worker needs a device-wide producer reservation, a bounded
status-zero poll outside the desktop and GPU locks, and an acknowledged
display rebind before offering proof to the arbiter. Device contexts
also need their own invalidation and recovery before they can submit
again. Ordinary hotplug and modeset continue through their existing
paths.
[Driver lifecycle](../kernel/drivers/virtio_gpu.c) · [S3 recovery](../kernel/ke/sleep.c)

## VirGL writer diagnostic

Build with `-DNOVA_WM_GL_SCANOUT_DIAG=ON` as its own experimental
profile. Use one active RAM primary on macOS UTM-derived QEMU with
`virtio-vga-gl,id=gpu,blob=on,hostmem=1G,max_outputs=2,xres=1920,yres=1080`
and a private Unix SPICE GL socket. In the normal signed-in desktop, run
`gltest present` and let it close its warmup window. Check its legacy
direct counters and, if capturing the warmup, the four quadrant colors.

The diagnostic observes an accepted legacy write on that output, waits
for the legacy overlay and notification worker to clear, and checks exact
VirGL2 capability replies and retirement of the captured write frontier
outside the desktop lock. It arms only after the signed-in session, output
binding, queue epoch and frontier are checked again. A software-only device
reports `[WM GL DIAG] refused arm; no 3D capability`.

Wait for `[WM GL DIAG] software ready serial`, then run `gltest writer`
or `gltest32 writer`. It presents one host-only VirGL texture with a
solid magenta client area. Observe `direct sealed serial` and
`direct delivered serial` for that write and sample the magenta RGB
pixels well within the client rectangle reported by the fixture. Capture
through the primary SPICE GL channel without moving the pointer or
changing focus. Send F8, then check `drained; fresh bitmap ticket` for
the same owner and `full software delivered serial` followed by disarm.
Sample cyan pixels in the same rectangle and press F9 to exit. A fresh boot
is required for the other PE architecture. This profile resumes legacy
software presentation after the successful handoff.

Pass `kernel-repaint` after `writer` to make F8 stop the writer without
an application invalidation. This checks that the kernel's private
request reaches user32 and schedules the full repaint.

## VirGL handoff to the Ring 3 scene

`-DNOVA_WM_GL_SCENE_DIAG=ON` is a separate experimental profile. It
starts the protected Ring 3 peer and uses the same VirGL warmup, direct
frame and fresh client bitmap proof. It enables full software scene
frames only after `[WM GL SCENE] qualified software upload` for the
captured allocation, binding, queue epoch and signed-in session.

The software writer retains the output while the broker stages the frame
and kernel cursor. The broker then releases the display
and filesystem locks while the arbiter verifies transfer and flush.
The broker revalidates the frame and peer before acknowledging the
scene. Check `[WM GL SCENE] first exact scene upload verified`, then
`[WM SCENE] Ring 3 presenter PID` and the peer's composed frame trace.
Capture the primary SPICE viewport to check the scene pixels after these
events. The diagnostic qualifies one active output and full frames.

Once the peer receives a verified scene ACK, a second eligible direct
submission may take the idle output. The broker retires the scene
generation under DesktopLock when the driver accepts the direct draw.
After the draw retires, the same client and backing generation must
publish a fresh full bitmap. A verified full software upload then opens
a new Ring 3 generation on the same output.

The optional `-DNOVA_WM_GL_SOFTWARE_FIRST=ON` setting starts the combined
diagnostic without a legacy producer. It requires an empty scanout
frontier on one owned VirGL primary, positive VirGL2 capability and
present-context replies, then a full fenced software upload on the same
binding. For a smoke run, wait for `software-first armed VirGL2`,
`qualified software upload`, and the first Ring 3 claim. Launch the typed
`gltest writer kernel-repaint` fixture, wait for direct delivery, then
press F8 to check that Ring 3 claims a new generation. Win+L uses the
same protected revocation path.

Press Win+L after the claim. The profile revokes the scene receipt and
retires submitted transfers before the protected desktop takes over.
Check `[WM GL SCENE] revoked binding`, the scene release and the
protected pixels in SPICE. A modeset, power transition, protected
screen or broker reset ends the handoff for that boot.

## Before activation

- Prepare a live producer context before arming and recover its context
  and attachment cache after queue reset. The narrow armed producer
  currently accepts host-only typed 2D textures. Scaling and Venus blob
  mirroring use the legacy fallback.
- The protected state stays input-blocked when retirement proof is lost
  and no acknowledged rebound has been observed. Forced shutdown and
  restart remain destructive platform paths. Direct low-level resume or
  raw framebuffer users must use the lifecycle handoff first. The
  current S3 resume and S0 raw-clear paths run through the sleep check.
  Hyper-V and WDDM surface migration are outside the VirtIO one-output
  profile.
- Verify full software, direct and recovered software pixels on the
  candidate GPU profile, including pointer movement during upload and a
  stopped writer during readback. On macOS, UTM's x86_64 QEMU framework
  exposes `virtio-vga-gl` and its native SPICE GL IOSurface path. A
  connected UTM window is an independent capture path when headless QMP
  returns black. First prove a known-color baseline on that frontend,
  then capture the unscaled guest viewport with
  `screencapture -l<windowid>` and check deterministic RGB samples. The
  Homebrew Cocoa build lists software VirtIO devices and can establish a
  software reference for that comparison.
