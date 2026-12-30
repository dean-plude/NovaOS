## The firewall's commands leave the kernel

`netsh advfirewall` is a program now, `C:\Windows\System32\netsh.exe`, and
no longer part of the kernel's Terminal, so scripts and installers can run
it too.

- Changing the firewall needs an administrator, as in Settings and on
  Windows: `sudo netsh advfirewall firewall add rule ...`. The Terminal
  used to let anyone change it. Showing rules and profiles needs nothing.
- It ends with exit code 1 when it could not do what it was asked.
- `netsh interface` and `netsh wlan` are still commands of the Terminal.
