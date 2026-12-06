program: **.NET Desktop Runtime 8** (App Store)
kind: runtime
rating: Bronze
works: With the App Store's .NET Runtime 8: .NET 8 programs start, single-file ones too, and run their managed code (PowerShell 7, which needs it, every night; HandBrake reaches its window)
problems: WPF programs start and decode images (NovaOS's Windows Imaging Component), but HandBrake's WPF window does not show yet; WinForms not checked
checked: nightly corpus ([`098-powershell.py`](../tests/appcorpus/098-powershell.py)), by hand (HandBrake)
