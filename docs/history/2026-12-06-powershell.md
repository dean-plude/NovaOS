## PowerShell 7 in the App Store, checked every night

PowerShell 7.4 is in the App Store as "PowerShell 7", and a new nightly
corpus test, `tests/appcorpus/098-powershell.py`, installs it with the
Store's button after the Store's .NET Runtime 8 and .NET Desktop
Runtime 8. Then `pwsh` runs a script that loads modules, writes JSON,
sorts a file, reads the registry, starts `cmd.exe` and reads its output,
runs a pipeline in a second runspace and catches a .NET exception.

Two things in NovaOS stopped it. PowerShell checks the system's
software restriction policy as it starts, and advapi32 had no Safer
functions (`SaferIdentifyLevel`, `SaferComputeTokenFromLevel` and the
rest), so it ended before it ran anything; they are there now, and
`acltest` checks them. And shell32's `SHGetFileInfo` did not answer
`SHGFI_EXETYPE`, which PowerShell asks of every program it runs to tell
a console program from a GUI one, so it took `cmd.exe` for a GUI program
and never read its output or exit code. It now reports what kind of
program a file is, as Windows does, and `apitest` checks it.
