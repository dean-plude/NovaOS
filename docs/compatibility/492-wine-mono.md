program: **Wine Mono 9.4** (App Store, Runtimes)
kind: runtime
rating: Bronze
works: The App Store installs it (its Windows Installer package, with the package inside it that registers its framework assemblies); .NET Framework programs start on it through NovaOS's `mscoree.dll`: its C# compiler (`mcs`) builds programs, and a console program runs threads, exceptions, files, LINQ and formatting, and a Windows Forms program shows its window with a label and a button, draws it and takes a click ([history](history/2026-12-28-wine-mono.md))
problems: Three applications checked so far: KeePass 2 ([KeePass](241-keepass.md)), Greenshot ([Greenshot](481-greenshot.md)) and Subtitle Edit ([Subtitle Edit](435-subtitle-edit.md)); WPF is not part of Wine Mono
checked: nightly corpus ([`099-wine-mono.py`](../tests/appcorpus/099-wine-mono.py))
