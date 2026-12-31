## The firewall's rules are a service

The firewall's profiles, its rules and the list of networks left the
kernel for a service, `mpssvc.exe` ("Windows Defender Firewall").

- The service works out what is in force on the network the PC is on and
  gives the kernel's filter engine one list of filters, again whenever a
  rule, a profile, the network or the PC's address changes. The kernel
  only compares each new connection with that list
  (`kernel/net/firewall.c`, 87 lines; it was 738).
- The list stays in force while the service is away, and `services.exe`
  starts a crashed one again. Before the service's first list, the kernel
  acts as on a Public network with no rules: what the PC starts passes,
  what others start does not.
- `hnetcfg.dll`, `netprofm.dll`, `netsh` and Settings ask the service on a
  pipe (`userland/firewall/fwask.h`). Reading is open to every program,
  changes need an administrator, and the registry holds the rules where
  Windows holds them, as before. With the service stopped, `netsh` says
  so in Windows' words.
- Names of rules and networks outside ASCII come back whole after a
  restart; the kernel had read them with question marks.
- The question a new network waits with (whether the PC may be
  discoverable there) is a small window of Settings' now, which the tray's
  network icon starts.
