# VirtIO scanout writer turns

The scene-test build contains a dormant arbiter for one owned RAM-backed
VirtIO output. Production code has no call to `UmScanoutArm`. Arming requires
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
unverified result keeps the output closed and pinned. The worker asks
for `WM_PAINT` when the window survives. A full `CTL_PRESENT` from the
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

## Before activation

- The existing VirtIO 2D flush waits synchronously under the GPU lock.
  Both GDI damage and the direct notification path need a nonwaiting
  submission with a verifiable delivery result. Publish
  `UmScanoutCpuFramePublished` only after confirmed full-frame delivery.
  For direct notification, capture the latest frontier while holding
  the desktop lock, poll it outside that lock, then recheck
  `UmScanoutAllowNotification` before enqueueing scanout readback.
  Serialize that readback with the next direct write.
- The current direct producer can wait in `slot3d` for queue capacity.
  An armed route needs nonwaiting submission and a complete partial
  submission contract before it can promise a lock-free wait path.
  [VirtIO queue](../kernel/drivers/virtio_gpu.c)
- Mode, hotplug, power, secure-desktop, and raw console paths must reserve
  the output before changing or writing its backing. The raw framebuffer
  console bypasses GDI. If verified retirement becomes unavailable,
  retain the pin until a separately verified output replacement or reset.
  [Display lifecycle](../kernel/wm/desktop.c) · [Framebuffer console](../kernel/hal/framebuffer.c)
