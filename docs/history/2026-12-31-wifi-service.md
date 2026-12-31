## Signing in to Wi-Fi is a service

What a Wi-Fi network asks for before its key handshake is checked outside
the kernel, in a service, `wlansvc.exe` ("WLAN AutoConfig").

- The service does WPA3-Personal's password check (SAE) and the sign-in of
  Enterprise networks (PEAP and EAP-TLS), with its TLS session. The kernel
  still drives the adapter: it hands each frame from the access point to
  the service and sends what comes back (`userland/include/novasignin.h`).
  The 4-way handshake and the later key changes stay in the kernel.
- The frames an access point or its sign-in server sends, certificates
  among them, are no longer read by kernel code.
- If the service crashes, `services.exe` starts it again, and a
  connection that is being made waits for it.
- The certificate stores are the machine's own registry keys and files
  now, not the kernel's: added roots are where they were, personal
  certificates are under `HKLM\SOFTWARE\Microsoft\SystemCertificates\MY`,
  and their private keys in `C:\Windows\System32\config\Keys`, which only
  administrators and the system may read. The service moves certificates
  that an earlier NovaOS kept.
- The kernel has no TLS, no root certificates and no `.pfx` reader any
  more. Of Mbed TLS it keeps what checks driver signatures and does the
  key handshake. Its random numbers have a file of their own
  (`kernel/ke/entropy.c`).
- The built-in roots are in `userland/certs/roots.c`.
