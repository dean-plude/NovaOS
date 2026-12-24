program: **PdfCraft 0.6.0** (ArtCraft; Rust, egui on wgpu)
kind: program
rating: Silver
works: Installs from the App Store and opens a PDF it is started on (as a double click on the file starts it) in a tab beside its tool list, drawn with the built-in OpenGL (llvmpipe)
problems: Editing, signing and converting PDFs not checked; its window started wider than a 1280x800 screen until NovaOS held windows to about the screen's size (2026-12-03, [size limits](HISTORY.md#windows-no-bigger-than-the-screen-allows)); since 2026-12-22 the test maximizes it and checks its window against a screenshot ([ArtCraft screenshots](HISTORY.md#artcraft-windows-checked-against-screenshots))
checked: nightly corpus ([`889-pdfcraft.py`](../tests/appcorpus/889-pdfcraft.py))
