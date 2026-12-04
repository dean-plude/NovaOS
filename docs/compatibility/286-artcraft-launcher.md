program: **ArtCraft Launcher 0.2.1** (ArtCraft; Rust, egui on wgpu)
kind: tool
rating: Bronze
works: Installs from the App Store and opens its window on the built-in OpenGL (llvmpipe), listing the twelve ArtCraft apps
problems: Installing and updating apps needs the internet, which the test machine lacks (it shows them as offline); closing the window keeps it running in the tray, its default, and NovaOS showed no tray icons until 2026-12-03 ([tray icons](HISTORY.md#tray-icons-on-the-dock)); it draws its own title bar and buttons, under which the desktop drew a second title bar until 2026-12-03 ([own title bars](HISTORY.md#programs-that-draw-their-own-title-bar)); not rechecked since
checked: by hand in QEMU (2026-10-12)
