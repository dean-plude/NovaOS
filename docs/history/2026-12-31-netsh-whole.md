## All of netsh is a program

`netsh interface ipv4` and `netsh wlan` moved from the kernel's Terminal
into `netsh.exe`, beside `netsh advfirewall`, so scripts and `cmd` can set
an address or join a Wi-Fi network too.

- Setting the address or the DNS servers needs an administrator, as on
  Windows: `sudo netsh interface ipv4 set address ...`. The Terminal used
  to let anyone do it. Showing them, and joining a Wi-Fi network, needs
  nothing.
- It ends with exit code 1 when it could not do what it was asked.
