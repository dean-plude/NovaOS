program: **ShareX 19.0.1** (App Store; portable, Windows Forms on its own .NET 9)
kind: program
rating: Bronze
works: Installs from the App Store (its portable zip, which carries its own .NET 9), opens its main window, and Print Screen (ShareX's default hot key) captures the whole screen to a PNG in its `Screenshots` folder, with the notification that follows ([history](history/2026-10-15-sharex.md)); Ctrl+Print captures a dragged rectangle (region capture), and both captures are copied to the clipboard ([history](history/2026-12-26-sharex-region.md))
problems: Its region capture window shows black instead of the screen it froze (the saved region is right); screen recording, uploads and the image editor not checked yet; its progress shows under its dock icon (since 2026-12-03, [history](HISTORY.md#progress-on-the-dock)); its tray icon shows on the dock since 2026-12-03 ([tray icons](HISTORY.md#tray-icons-on-the-dock)), not yet rechecked; the first start takes minutes without KVM
checked: nightly corpus ([`960-sharex.py`](../tests/appcorpus/960-sharex.py))
