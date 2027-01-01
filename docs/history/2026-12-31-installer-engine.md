## The installer writes disks from a program of its own

- Installing NovaOS (partitions, formatting, shrinking Windows, copying
  the system, the firmware's boot entry) was done by the kernel for Setup's
  window. `setuphost.exe` does it now, for the window and for `install` in
  the Terminal. It goes on if the window is closed, as before.
- It writes the disk through `\\.\PhysicalDriveN`. An administrator's
  program can read any disk's sectors that way, and write a disk once it
  has taken it from the system, which unmounts that disk's drives
  meanwhile. Drive C:'s own volume can't be written while it is in use, and
  an ordinary program can do neither.
- If `setuphost.exe` ends half way, the disk goes back to the system and
  Setup says that the installation failed.
- `NtQuerySystemEnvironmentValueEx` and `NtSetSystemEnvironmentValueEx`
  read and write the firmware's variables, for administrators.
- `tests/host/setup_install.c` runs the engine on disks in memory: each way
  to install, and a disk that fails part way, after which Windows'
  partitions and files must be whole.
