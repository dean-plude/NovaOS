## The Terminal's commands are programs

The commands the Terminal ran inside the kernel are programs now, which
`cmd.exe` and scripts can run too:

- `nova.exe` has NovaOS's own: `update`, `install`, `systemreset`,
  `devices`, `mem`, `dmesg`, `crashes`, `vol`, `sync`, `watchdog`,
  `hwcheck`, `usbcheck`, `profile` and `trace`. The Terminal runs them by
  those names; elsewhere it is `nova update`.
- `certutil.exe` and `tasklist.exe` are new, and `taskkill` and `whoami`
  are the programs that were there already.

What changes the PC asks for an administrator, as on Windows. Before, the
Terminal did it for whoever sat at the keyboard: `sudo install`,
`sudo systemreset /keep`, `sudo update channel URL`, `sudo watchdog test`,
and `sudo certutil` to add or remove a certificate. `update` and
`update install` work without it.

`taskkill` closes a program's windows, and stops it at once with `/F`, as
on Windows. The Terminal's own used to stop it in either case.

A program can open a page of Settings by its name on Windows:
`ShellExecute` takes `ms-settings:display` and the others.
