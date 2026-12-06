program: **PowerShell 7.4** (App Store)
kind: tool
rating: Gold
works: The App Store installs it in `C:\Programs\PowerShell`; once ".NET Runtime 8" and ".NET Desktop Runtime 8" are installed from the App Store, `pwsh` runs scripts: modules loaded on demand, JSON, files, regular expressions, the registry drive, a second runspace, and programs it starts, with their output, `2>&1`, redirection to a file and the exit code
problems: The App Store does not install the two .NET runtimes it needs by itself; not checked interactively in a Terminal
checked: nightly corpus ([`098-powershell.py`](../tests/appcorpus/098-powershell.py))
