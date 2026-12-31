## The Terminal leaves the kernel

The Terminal is a program, `novaterminal.exe`. If it fails, its window
closes and the rest of NovaOS carries on. The programs that ran in it end
with it, as when a console window closes on Windows.

- It shows the program it runs through a pseudo console, the same one other
  terminal programs get from `CreatePseudoConsole`.
- A program that asks for a console of its own (`CREATE_NEW_CONSOLE`, or
  `start` in `cmd`) gets a Terminal window from `CreateProcess`, not from
  the kernel.
- Its own commands (`dir`, `cd`, `copy`, `del`, `type`, `echo` and the like)
  use Windows' file calls with the user's rights. Before, the kernel did
  them for whoever sat at the keyboard, so `del` could remove a file of
  `C:\Windows`. `sysinfo` and `uptime` are `nova.exe`'s.
- `store install`, `store update NAME` and `store remove` ask for an
  administrator first, as Windows' `winget` does.
- Text a program prints in red, or in the grey that means less important,
  keeps that colour.
