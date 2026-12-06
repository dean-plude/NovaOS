## .NET Runtime 10, bat and fzf in the App Store

.NET 10 passed the nightly corpus but was not in the App Store. It is now,
as ".NET Runtime 10": Microsoft's portable zip, unpacked into
`C:\Programs\dotnet` beside .NET 8, where .NET programs look for it. The
nightly .NET test installs it with the Store's button instead of
assembling the runtime from NuGet packages, then runs the culture and
unhandled-exception programs on it.

The Store took .NET Runtime 8 as installed whenever `dotnet.exe` was
there, so installing .NET 10 first would have hidden it. Each runtime is
now recognised by its own `Microsoft.NETCore.App` version folder.

bat and fzf worked when checked by hand. They are in the App Store too,
with new nightly tests (`012-bat.py`, `015-fzf.py`) that install them
with the Store's button: bat prints a file with line numbers and lists
its syntax set's languages, and fzf filters lines piped to it.
