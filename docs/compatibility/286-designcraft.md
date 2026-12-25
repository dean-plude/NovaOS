program: **DesignCraft 0.6.0** (ArtCraft; Rust, egui on wgpu)
kind: program
rating: Silver
works: Installs from the App Store; with "Mesa 3D", "DXVK" and "VKD3D-Proton" from the App Store it gets a Direct3D 12 device (VKD3D-Proton on lavapipe) and opens its welcome page (new document sizes, tools and Properties panel), about two and a half minutes after start under QEMU without KVM; makes a new document, takes a rectangle drawn on its page and saves the document through its Save As dialog
problems: The saved document is only checked to be there, not opened again; its window started wider than a 1280x800 screen until NovaOS held windows to about the screen's size (2026-12-03, [size limits](HISTORY.md#windows-no-bigger-than-the-screen-allows)); since 2026-12-22 the test maximizes it and checks its window against a screenshot ([ArtCraft screenshots](HISTORY.md#artcraft-windows-checked-against-screenshots)); without the three App Store runtimes it exits at start, as on Windows it asks only for Direct3D 12 at first and NovaOS has no Direct3D 12 adapter of its own
checked: nightly corpus ([`891-designcraft.py`](../tests/appcorpus/891-designcraft.py))
