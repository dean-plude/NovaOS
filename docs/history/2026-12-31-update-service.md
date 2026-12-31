## The updater is a service

NovaOS's updater runs as a service, `novaupdate.exe` ("NovaOS Update"),
instead of in the kernel.

- The service reads the update channel, checks its signature and downloads
  the new kernel and boot loader with `winhttp.dll`. Settings' NovaOS
  Update page and `update` in the Terminal ask it over a named pipe
  (`userland/include/novaupdate.h`). A program of low integrity can only
  read how an update goes.
- The kernel keeps what a running program cannot do: it checks the
  SHA-256 and the stamped version of the files it is handed, writes them
  beside the installed system, and finishes or throws away the update at
  the next start. It takes files from an administrator or the system only.
- If the service crashes, `services.exe` starts it again.
- The kernel's own HTTP client (`kernel/net/http.c`) and the TLS it used
  are gone, as the App Store, the Terminal and the updater all download
  outside the kernel now. What is left of the kernel's TLS signs in to
  Wi-Fi networks that ask for a certificate or a user name.
- The release key's public half goes in
  `userland/programs/novaupdate/key.h` (it was `kernel/fs/update_key.h`).
