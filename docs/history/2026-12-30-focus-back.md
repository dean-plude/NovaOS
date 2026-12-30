## The focus goes back to the window that had it

When the active window closes or hides, and no owner takes the focus, the
window that was active before it gets the focus back, as on Windows. Before,
the topmost other window got it.

The WebView2 corpus test runs its host from the Terminal and types the next
command as soon as the host exits. The browser's own windows outlived the
host for a moment, sat above the Terminal, and took the focus, so the first
keys of the next command were lost ("d.exe" for "cmd.exe"). guitest now
closes its active window with another window above the one it came from and
checks that the focus comes back.

The test showed a second gap. A program marks its own window inactive when
it shows another window, and learns from the kernel when the first one is
active again. When the second window closed before the kernel's next look,
the first window had gone inactive and come back between two looks, so the
program was never told. GetForegroundWindow then returned no window. Each
window now counts the times it becomes active, and the kernel reports a
change in that count too.
