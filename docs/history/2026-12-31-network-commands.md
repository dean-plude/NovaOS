## ping, nslookup and ipconfig leave the kernel

`ping`, `nslookup` and `ipconfig` are programs now, in
`C:\Windows\System32`, and no longer part of the kernel's Terminal, so
`cmd`, batch files and installers can run them, read what they print and
test their exit codes.

- `ping` prints Windows' lines and ends with 0 when anything answered, 1
  when nothing did. It also takes `-l`, `-i`, `-w` and `-t`, and says who
  answered that a host could not be reached.
- `iphlpapi.dll` has the ICMP calls: `IcmpSendEcho`, `IcmpSendEcho2`,
  `Icmp6SendEcho2` and `IcmpParseReplies`, waiting, with an event or with
  an APC. .NET's `Ping` and network monitors are built on them; before,
  they failed to find the function.
- `ipconfig /release6` and `/renew6` change the network for everyone, so
  they need an administrator, as on Windows (`sudo ipconfig /renew6`).
- `nslookup` prints a name's every address, and says so when asked for
  what it does not do (another server, other record types).
- The adapter's description had three copies of one layout, in the kernel,
  `iphlpapi.dll` and `netprofm.dll`; it is `novanet.h` now.
