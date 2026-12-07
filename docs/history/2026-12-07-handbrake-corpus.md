## HandBrake joins the app corpus

HandBrake, a WPF program on .NET 8, was only ever checked by hand, and
its window had not shown. The corpus now installs it as a user would,
from the App Store with the .NET Runtime 8 and .NET Desktop Runtime 8
first, starts it, and compares its main window with a reference.

A program's first corpus run has no reference screenshot. The log now
carries that run's screenshot as base64 PNG, as it already did when a
screenshot differed, so the reference can be made from the log alone.
