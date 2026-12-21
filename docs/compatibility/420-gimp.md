program: **GIMP 2.10.38** (App Store; 64-bit, GTK 2, Inno Setup installer)
kind: program
rating: Silver
works: Installs from the App Store (its Inno Setup installer, silently) and opens a PNG: on the first start it registers its plug-ins (each one a program it starts and talks to over pipes), then shows the picture in its single-window layout ([history](history/2026-10-14-gimp.md)); its console runs a Script-Fu batch that loads the picture, inverts its colours, scales it and exports it as a PNG ([history](history/2026-12-21-gimp-script-fu.md))
problems: The TWAIN plug-in (scanning; a 32-bit program) does not start; one Python plug-in (Spyrogimp) crashed once while registering (a fault in `GetProcAddress` called from `libintl`, not reproduced); painting by hand in its window and printing not checked yet; the first start takes minutes without KVM
checked: nightly corpus ([`957-gimp.py`](../tests/appcorpus/957-gimp.py))
