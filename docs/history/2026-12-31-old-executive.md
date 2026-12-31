## The kernel's first executive is gone

The kernel still had its first NT layer: an object manager, a process
manager with its own `EPROCESS` and `PEB`, a registry in memory, a security
monitor, an I/O manager, section objects, a loader with built-in stub DLLs,
a VFS with an initial ramdisk, and a CSRSS half. It started all of them at
every boot, but programs have not reached them since `kernel/um/` took over
their system calls; only two boot self-tests did. They left.

- A system call goes to its service in `kernel/um/` and nowhere else.
- The boot self-test of user pointers stays, and copies both ways now; the
  test of the old process manager, and the boot's demo threads, went.
- Functions that nothing called went with them, across the kernel. A link
  that drops unreached functions found them.
- The kernel's Mbed TLS settings are the 40 options it uses, in place of a
  copy of the library's 4,400-line default file. It builds no clock,
  key exchange or random-number code any more.
