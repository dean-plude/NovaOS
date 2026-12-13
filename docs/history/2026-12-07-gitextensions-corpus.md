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

Its first window is a language chooser whose flags were black boxes.
gdi32's BitBlt and StretchBlt copied the source whatever raster
operation they were given; Windows Forms builds an image list's colour
bitmap by blackening it wherever the transparency mask is white (the
DSna operation), and with a plain copy every flag came out black. Blits
now combine source, destination and brush by the raster operation's
truth table, so SRCAND, SRCPAINT, SRCINVERT and the rest work too.
PatBlt, and a BitBlt whose operation doesn't use its source, now go by
the same table: DSTINVERT inverts what is there and PATINVERT combines
it with the brush, where both used to paint the brush over it.

With the App Store's window closed before the screenshot, Git Extensions'
language chooser is now the corpus's reference for it. Git Extensions is
rated Bronze (it starts; its git work is not checked yet) and .NET
Desktop Runtime 10 Gold (it runs Windows Forms once .NET Runtime 10 is
installed).

With the screenshot matching, its first run showed that closing the language chooser does not end Git Extensions: a next window of its kept the keyboard from the Terminal. A second Alt+F4 two and a half minutes later (a new `close_gap` option of the corpus, beside `closes`) did not end it either. What ended it both times was the Ctrl+C the corpus sends once the Terminal stops answering (exit code -1, from the thread Windows starts for a console Ctrl+C handler), so the earlier guess that the next window was its settings is unconfirmed.

The corpus cannot download its screenshots from here, so Ctrl+Alt+F12, which the corpus presses when a command does not finish, now also lists every window on the serial log, topmost first: its title, whether it has the keyboard, whether a modal dialog disables it, which window owns it and its program. The next run says what that window is.

It did. After the language chooser, Git Extensions asks whether it may send usage data, a Yes/No box that Alt+F4 leaves open (on Windows as here), and with no git installed it then shows its "Git executable not found" task dialog. The Terminal stopped answering because the corpus typed `echo ready` into that dialog: its Enter pressed the focused "Find git executable" link, which opened the "Open" file dialog the window list showed. The corpus now closes it with Alt+F4 for the language chooser, "n" for the usage question and Alt+F4 for the task dialog, which Cancel ends with Git Extensions' own exit code -1 (`closes` takes a list of keys as well as a count). That task dialog had no caption: WinForms leaves it NULL, and comctl32 now uses the program's file name then, as Windows does.
