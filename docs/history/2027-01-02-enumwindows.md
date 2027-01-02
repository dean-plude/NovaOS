## EnumWindows lists other programs' windows

`EnumWindows` (and `EnumDesktopWindows`) now lists every top-level window,
as on Windows: the program's own, then the other processes' windows that
the desktop shows, top-most first. Before, it listed only the program's own
windows, so programs that look for another program's window this way found
nothing. Task Manager now counts programs with a window as apps.
`taskkill` without `/F` can close a program by asking its window to close,
where it used to say the program could only be ended by force. proctest
checks that the Terminal of a console it starts is in the list.
