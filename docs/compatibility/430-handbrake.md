program: **HandBrake 1.9.0** (App Store)
kind: program
rating: Silver
works: Installs from the App Store with its .NET Runtime 8 and .NET Desktop Runtime 8; starts on .NET 8, loads libhb and opens its WPF main window, drawn through NovaOS's DirectWrite and Windows Imaging Component; opens an H.264 and AAC clip given on its command line (scan, source details and preview pictures) and encodes it with the default preset (Fast 1080p30, x264 and AAC) into `C:\Videos`, in its worker process as on a PC with four or more processors, driven over HTTP through NovaOS's HTTP Server API ([history](history/2026-12-16-handbrake-encode.md), [worker](history/2026-12-20-handbrake-worker.md))
problems: Opening a source through its file dialog, hardware encoders and the queue's other options not checked
checked: nightly corpus ([`962-handbrake.py`](../tests/appcorpus/962-handbrake.py))
