## HandBrake joins the app corpus

HandBrake, a WPF program on .NET 8, was only ever checked by hand, and
its window had not shown. The corpus now installs it as a user would,
from the App Store with the .NET Runtime 8 and .NET Desktop Runtime 8
first, starts it, and compares its main window with a reference.

A program's first corpus run has no reference screenshot. The log now
carries that run's screenshot as base64 PNG, as it already did when a
screenshot differed, so the reference can be made from the log alone.

Crash reports say more too. An event that a program logs (a .NET crash
with its stack trace, say) now reaches the kernel log whole, up to 4000
characters over several lines, where before it stopped after one line.
RaiseFailFastException also names the module and offset of the address
that failed, next to the raw address.
