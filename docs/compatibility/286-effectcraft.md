program: **EffectCraft 0.8.0** (ArtCraft; Rust, egui on wgpu)
kind: program
rating: Silver
works: Installs from the App Store and opens full screen on its welcome page with an untitled project, drawn with the built-in OpenGL (llvmpipe); makes a new composition (Comp 1, HDTV 1080) and saves the project through its Save As box
problems: Layers, effects and rendering not checked; it draws its own title bar and buttons, under which the desktop drew a second title bar until 2026-12-03 ([own title bars](HISTORY.md#programs-that-draw-their-own-title-bar))
checked: nightly corpus ([`888-effectcraft.py`](../tests/appcorpus/888-effectcraft.py))
