program: **WordCraft 0.5.0** (ArtCraft; Rust, egui on wgpu)
kind: program
rating: Silver
works: Installs from the App Store, opens a blank document under its ribbon (drawn with the built-in OpenGL, llvmpipe), takes a typed line and saves it as .docx through the Save dialog
problems: Its window started wider than a 1280x800 screen until NovaOS held windows to about the screen's size (2026-12-03, [size limits](HISTORY.md#windows-no-bigger-than-the-screen-allows)); since 2026-12-22 the test maximizes it and checks its window against a screenshot ([ArtCraft screenshots](HISTORY.md#artcraft-windows-checked-against-screenshots))
checked: nightly corpus ([`889-wordcraft.py`](../tests/appcorpus/889-wordcraft.py))
