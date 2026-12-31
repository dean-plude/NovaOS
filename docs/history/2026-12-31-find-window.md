## Programs find each other's windows

`FindWindow` and `FindWindowEx` search the windows other programs have on
the desktop too, topmost first, and `SetForegroundWindow` brings one of
those to the front. Both looked at a program's own windows only, so a
program that lets one copy of itself run opened a second one. Settings
started again now gives its page to the window that is open. `xpwin`
checks both across two processes.
