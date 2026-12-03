- **Ring 3 compositor performance (M9)**: consolidate the existing software
  compositor before adding graphics features. Measure the baseline, remove
  avoidable surface and output copies with kernel-owned shared buffers, move
  scene scheduling to events, and reduce redraw work with bounded damage
  regions and conservative occlusion. Preserve Win32/WoW64, display security,
  acrylic output, and VirGL writer ordering. Track verified gates and open
  safety prerequisites in
  [the M9 implementation report](luceos/WM_RING3_PERFORMANCE.md).
