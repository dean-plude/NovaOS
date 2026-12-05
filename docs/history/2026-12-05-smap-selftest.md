## SMAP: the boot self-test no longer hides the stray accesses it looks for

SMAP's report names each place in the kernel that touches a program's
memory directly once, the first time it does.  The boot self-test of
user pointers set up its pretend program's memory through the program's
own addresses, so nine of its lines, and the shared `memcpy` and `memset`,
were reported at every boot.  Every later access from those two routines,
wherever it came from, went unreported.

- The self-test now sets up and reads its pretend program's memory
  through the kernel's own view of the same pages.
- It checks that nothing it drives, the syscalls and the copy routines
  included, touched a program's memory directly, and fails if one did.
- The `smap` core self-test now also requires that boot self-test to have
  passed; until now no test looked at its result.
