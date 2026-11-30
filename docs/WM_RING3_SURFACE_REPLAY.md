# Win32 client bitmap snapshot replay

1. Build NovaOS on macOS with `NOVA_WM_ROLE_TEST=ON`, `NOVA_WM_DISPLAY_TEST=OFF` and `NOVA_WM_SCENE_TEST=OFF`. Boot to the ordinary desktop at its default display scale and wait for the serial line that confirms the compositor acknowledged sequence 1.
2. Run `C:\Windows\System32\nova-wm.exe` in Terminal. It exits successfully and reports `ordinary launch denied surface list and copy`. The probe checks that both calls return access denied and preserve their output sentinels.
3. Run `start winhello` and leave the window visible. The authorized peer should print `stale surface generation and out-of-bounds slice rejected`, then `copied Win32 bitmap <id> generation <generation> sample 002e1e1e 002e1e1e 002e1e1e 002e1e1e` on serial. The sample covers 2×2 client pixels in the solid background below the banner.
4. Close WinHello and wait for `previous surface no longer exposed and old copy rejected`. This checks that the old descriptor fails after its window closes and the failed copy leaves the output unchanged.

The peer reads the snapshot through its private control connection. The role-only build continues to draw the desktop through the kernel compositor during this replay.
