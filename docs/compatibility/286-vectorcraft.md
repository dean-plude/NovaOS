program: **VectorCraft 0.9.0** (ArtCraft; Rust, egui on wgpu)
kind: program
rating: Bronze
works: Installs from the App Store and opens full screen on its welcome page, drawn with the built-in OpenGL (llvmpipe)
problems: Drawing and saving not checked; it draws its own title bar and buttons, under which the desktop drew a second title bar until 2026-12-03 ([own title bars](HISTORY.md#programs-that-draw-their-own-title-bar)); not rechecked since
checked: nightly corpus ([`887-vectorcraft.py`](../tests/appcorpus/887-vectorcraft.py))
