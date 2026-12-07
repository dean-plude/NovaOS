# SMAP: with CR4.SMAP on, the kernel reaches a program's memory only
# through the copy routines (STAC/CLAC in uaccess.asm).  Every self-test's
# system calls go through them; this one checks that the test machine has
# SMEP and SMAP and that the kernel turned both on, and that the boot
# self-test of user pointers (ke/probe_test.c) passed, which includes that
# none of the system calls it drives reached a program's memory directly.
# A stray access elsewhere is stopped, with the kernel's crash screen (a
# Windows driver's own code may still reach its caller's buffer, as on
# Windows); the runner prints where at the end of the job.
DOC = ('`smap` (the kernel turned SMEP and SMAP on, and a program\'s system calls still copy its memory '
       'in and out)')
TESTS = [
    Test('smap', 'umiptest', [r'umiptest: \d+ passed, 0 failed'],
         boot_expect=[r'\[PAGING\] SMEP enabled', r'\[PAGING\] SMAP enabled',
                      r'\[PROBE\] User-pointer self-test: \d+ passed, 0 failed']),
]
