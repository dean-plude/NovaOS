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

## Before activation

- Prepare a live producer context before arming and recover its context
  and attachment cache after queue reset. The narrow armed producer
  currently accepts host-only typed 2D textures. Scaling and Venus blob
  mirroring use the legacy fallback.
- Verify guest-visible full software, direct and recovered software
  pixels on the target GPU profile, including pointer movement during
  upload and a stopped writer during readback.
- Mode, hotplug, power, secure-desktop, and raw console paths must reserve
  the output before changing or writing its backing. The raw framebuffer
  console bypasses GDI. If verified retirement becomes unavailable,
  retain the pin until a separately verified output replacement or reset.
  [Display lifecycle](../kernel/wm/desktop.c) · [Framebuffer console](../kernel/hal/framebuffer.c)
