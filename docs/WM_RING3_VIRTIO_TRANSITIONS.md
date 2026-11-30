# Ring 3 software composition and VirtIO direct presentation

Source baseline is `aaabdafa`. The experimental broker currently accepts
Bochs software output without VirtIO 3D. This design keeps GPU resources and
scanout in the kernel. A later VirtIO profile can give the peer only the
existing staged software raster while selecting one scanout writer at a time.

## Where ownership changes

1. **Software to direct.** In `UmGuiGpuPresent`,
   keep the existing HWND ownership, geometry, format, occlusion and
   `DisplayHeadScreen` checks. Split the geometry test in `overlay_alone`
   from its current `UmWmDisplayActive` exclusion. After successful
   preflight and before the first `VgpuOverlayPresent` submission, take
   a direct reservation under `DesktopLockAlone` and call
   `UmWmDisplayReset`. The reset releases the software generation. Include
   the reservation in `scene_ready`, which gates both `scene_query` and
   the live publish check in `scene_present`. The desktop lock serializes
   scanout writes. A peer already staging pixels outside that lock can
   finish its copy, then fails revalidation. Choose a full legacy frame
   before the first direct overlay when other desktop pixels need repair.
   Reserve the notification worker before submitting.
   [GUI presentation](../kernel/um/um_gui.c) · [Scene broker](../kernel/um/um_wm.c)
2. **Direct to draining.** Stop admitting direct writes under the same
   lock. Apply the gate both in `UmGuiGpuPresent` and at the
   `gui_damage` / `gui_flip` sites that restore overlays. Use
   `UmGuiGpuStop`, `overlay_free` on window teardown, lost occlusion
   eligibility and mode/session/driver changes to enter drain when the
   last direct overlay is gone. `UmGuiGpuStart` only re-enables future
   requests from that app. The next eligible present requests ownership.
3. **Draining to software.** Capture the last submitted scanout fence and a
   monotonic output identity under the desktop lock. Wait in a worker after
   dropping desktop and file locks. The worker reacquires the desktop lock
   after the wait, checks the identity, fence result, and writer state, and
   reports completion. The state is still draining while any scanout write
   is unaccounted for. Legacy and Ring 3 CPU writes share the same output
   backing and need the same exclusion during this interval.
   Request a full software repaint of affected clients and confirm their
   bitmap presents before reuse of the snapshots. `present_damage` is the
   `CTL_PRESENT` hook. Its current invalidation lacks a content serial.
   `surface_generation` reflects backing and scale identity. Use a distinct
   bitmap-present serial or an explicit complete-coverage acknowledgement
   for the previously direct rectangle. Keep that record under the
   existing GUI lock or publish it after dropping that lock. A hidden or
   destroyed window no longer needs a bitmap. Invalidate the saved
   background, renew the scene generation, and admit a full Ring 3 frame
   through the existing broker check. Keep legacy rendering available while waiting for client
   pixels after the GPU has drained.

For an initial VirtIO profile, require an owned RAM-backed `DRV_VIRTIO`
primary with an off-screen GDI raster, one active head at the start, matching
mode, pitch and capacity, and the ordinary role, secure desktop and scene
checks. Driver identity and output generations belong in the HAL. Match the generation as well as
physical address, pitch, geometry and page state. A modeset can reuse an
address with the same geometry. [Display HAL](../kernel/hal/display.c)

## Fence and failure boundaries

- `shown_thread` takes the notification out of `g_shown` under
  `g_shown_lock`, clears that slot, and calls `VgpuPresentWait` without
  holding the spin lock. It then takes the desktop lock for
  `VgpuScreenTouch` and `DisplayHeadShow`. An empty notification slot
  can coincide with in-flight writes. Track outstanding writes separately
  from this coalesced notification. Record the output identity with each
  notification and drop mismatched notifications after reacquiring the
  desktop lock. The small wait guard in this branch skips notifications
  on timeout. It does not act as a drain or a device reset.
- `overlay_write` queues the final
  `g_psync` marker for successful submissions. A partial submission can
  return false before that marker. Preserve the fence for every submitted
  transfer or reserve the entire batch including a terminal fence before
  submission. A timeout, dead timeline or partially queued write leaves
  ownership unresolved. An error response can advance the timeline in
  `reap`. Distinguish ordered retirement from successful presentation.
  Keep old scanout backing and lent or attached resources alive until
  retirement or confirmed device reset. `VgpuShow` currently frees old RAM
  after the 2D scanout switch. The mode, hotplug, power and secure paths
  need the drain before freeing or repurposing it, or a fresh backing
  allocation with retirement deferred. A timeout must leave the software
  lease blocked. For a secure screen, switch to verified safe backing or
  fail closed rather than sharing the affected scanout.
  [VirtIO driver](../kernel/drivers/virtio_gpu.c)
- The existing desktop lock nests ahead of the file-system lock. Direct submission enters the driver's
  `g_lock` after desktop acquisition. Do not add a drain that holds
  desktop, FS, GUI or GPU spin locks across a wait, or acquires desktop
  from the driver's spin lock. The existing `shown_add` fallback and
  different-output branch have synchronous waits, and the overlay restore
  hooks call synchronous `VgpuOverlayShow`. Keep those outside the new drain.
  The first supported profile has one active output and requires an available
  worker. Pin the screen resource until that worker has completed.
  [Desktop lock implementation](../kernel/um/um.c)
- The direct phase still uses legacy CPU damage and cursor save-under
  writes. Reserve the CPU write turn before `GdiPresent` or a cursor write
  touches scanout. Block new direct submissions, drain overlapping GPU
  writes and then allow the CPU copy, overlay restore and flush in order.
  For one output, drain the whole output initially. The damage hook runs
  after the CPU copy, too late to arbitrate that write.
- `GdiPresent` calls `DisplayHeadDamage` after its copy. The HAL invokes
  `gui_damage` before the VirtIO 2D transfer and flush. With an exclusive
  software lease, those overlay writes must already be disabled. Keep
  cursor save-under ordering in the kernel. `DisplayFlip` calls `gui_flip`
  only on Bochs page flipping. The RAM-backed VirtIO primary is single-page.
  Its current `VgpuFlush` interface discards the 2D submission result.
  Report that result to the broker before interpreting ACK as a displayed
  frame on a faulty device.

## Native macOS replay profile

Use the x86_64 QEMU executable and render server from the UTM QEMU bundle.
The working baseline used QEMU 10.0.12 and a private SPICE Unix socket with
`gl=on`. Set `NOVARUN_QEMU`, `RENDER_SERVER_EXEC_PATH`, `NOVARUN_OVMF`,
`NOVA_IMG` and `NOVA_TEST_DISK` to the host executable, render server, x86
EDK2 firmware, NovaOS image, and a disposable FAT data disk with the offline
Mesa and test PE fixtures. Launch only NovaOS, with TCG and guest networking
disabled:

```sh
run_dir=$(mktemp -d /tmp/nova-virgl.XXXXXX)
"$NOVARUN_QEMU" -L "$(dirname "$NOVARUN_OVMF")" -machine q35 -accel tcg \
  -cpu qemu64,+rdtscp,+ssse3,+sse4.1,+sse4.2,+popcnt,+xsave,+xsaveopt,+avx,+f16c \
  -m 2048 -smp 2 -drive "if=pflash,format=raw,readonly=on,file=$NOVARUN_OVMF" \
  -drive "format=raw,file=$NOVA_IMG,snapshot=on" \
  -drive "format=raw,file=$NOVA_TEST_DISK" -nic none -display none \
  -vga none -device virtio-vga-gl,id=gpu,blob=on,hostmem=1G,max_outputs=2,xres=1920,yres=1080 \
  -spice "unix=on,addr=$run_dir/spice.sock,disable-ticketing=on,gl=on" \
  -qmp "unix:$run_dir/qmp.sock,server=on,wait=off" -serial "file:$run_dir/serial.log"
```

Two advertised outputs let `virtio_takeover` move the boot VGA onto the
RAM-backed VirtIO primary. Leave the second output disconnected for
the first profile and require the serial `has 2 outputs: the primary
monitor is its output 1` line plus one active GDI head. A one-output
virtio-vga profile leaves the existing Bochs primary and is a separate
direct-path control. Use QMP `screendump` to PPM with the UTM build.
The existing OpenGL present fixture supplies exact x64 and x86 quadrant checks under virgl. Use its direct
and readback behavior as a control. For the transition test, close the
native Terminal before starting the scene and require the software
claim and client pixels, then release of its generation and a fenced
direct frame, then stopped direct writes, a fresh bitmap and a higher
software generation with exact pixels. Run overlap, mode, lock, and
forced fence-failure controls. Confirm the boot reports active VirtIO
3D. The current macOS backend baseline provides GL 2.1 for these checks.
The stricter GL and Venus suites are separate from this profile.
[OpenGL present fixture](../tests/selftest/graphics/112-gltest-present.py)
