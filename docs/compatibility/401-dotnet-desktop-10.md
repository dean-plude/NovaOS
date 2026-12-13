program: **.NET Desktop Runtime 10** (App Store)
kind: runtime
rating: Gold
works: The App Store installs it in `C:\Programs\dotnet` (install ".NET Runtime 10" first); Windows Forms programs start on it: Git Extensions shows its first window, then its question, Settings and main window, and ends when they are closed
problems: The App Store does not install ".NET Runtime 10" by itself; WPF programs not checked
checked: nightly corpus ([`963-gitextensions.py`](../tests/appcorpus/963-gitextensions.py))
