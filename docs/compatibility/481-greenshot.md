program: **Greenshot 1.2.10** (App Store; .NET Framework, Windows Forms, on Wine Mono)
kind: program
rating: Silver
works: Installs from the App Store, whose Get installs Wine Mono first; asks for its language on its first start, sits in the notification area, and Print Screen opens its region capture over the frozen screen with its magnifier at the pointer; a dragged rectangle brings up its menu of destinations, and "Save directly" saves the region as a PNG on the desktop ([history](history/2026-12-28-greenshot.md))
problems: Its image editor, uploads and window capture not checked yet
checked: nightly corpus ([`872-greenshot.py`](../tests/appcorpus/872-greenshot.py))
