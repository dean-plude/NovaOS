program: **PdfCraft 0.6.0** (ArtCraft; Rust, egui on wgpu)
kind: program
rating: Bronze
works: Installs from the App Store and opens on its welcome page and tool list, drawn with the built-in OpenGL (llvmpipe)
problems: Opening and editing PDFs not checked; its window started wider than a 1280x800 screen until NovaOS held windows to about the screen's size (2026-12-03, [size limits](HISTORY.md#windows-no-bigger-than-the-screen-allows)); since 2026-12-22 the test maximizes it and checks its window against a screenshot ([ArtCraft screenshots](HISTORY.md#artcraft-windows-checked-against-screenshots))
checked: nightly corpus ([`889-pdfcraft.py`](../tests/appcorpus/889-pdfcraft.py))
