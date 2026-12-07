## Git Extensions and .NET Desktop Runtime 10

The App Store lists .NET Desktop Runtime 10, Microsoft's portable zip of
the Windows Forms and WPF libraries for .NET 10, beside .NET Runtime 10.
.NET Desktop Runtime 8 now counts as installed only when its own version
folder is there, so installing the .NET 10 one doesn't make the .NET 8
one look installed.

The Store also lists Git Extensions, a graphical front end for git
written in Windows Forms on .NET 10. The nightly corpus installs it from
the Store with both .NET 10 runtimes first, starts it and compares its
first window with a reference screenshot.
