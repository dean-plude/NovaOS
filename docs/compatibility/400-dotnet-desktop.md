program: **.NET Desktop Runtime 8** (App Store)
kind: runtime
rating: Bronze
works: With the App Store's .NET Runtime 8: .NET 8 programs start, single-file ones too, and run their managed code (PowerShell 7, which needs it, every night)
problems: WPF programs show their windows (HandBrake's main window, every night), but only that one WPF program is checked; WinForms not checked
checked: nightly corpus ([`098-powershell.py`](../tests/appcorpus/098-powershell.py), [`962-handbrake.py`](../tests/appcorpus/962-handbrake.py))
