## SMAP now stops the kernel touching a program's memory

Since SMAP was turned on, a kernel access to a program's memory outside
the copy routines was only reported and let through.  The boot self-test
and every program in CI's full app run now come through with no such
access, so it is stopped: the kernel reports where it happened, with the
calls that led there, and shows its crash screen rather than reading or
writing what a program chose.

- Windows drivers keep reaching their caller's buffer directly, as Windows
  lets them (METHOD_NEITHER I/O), both in their own code and in kernel
  routines they call.
- The boot log says `[PAGING] SMAP enabled`.
