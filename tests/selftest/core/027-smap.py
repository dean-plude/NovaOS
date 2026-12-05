# SMAP: with CR4.SMAP on, the kernel reaches a program's memory only
# through the copy routines (STAC/CLAC in uaccess.asm).  Every self-test's
# system calls go through them; this one checks that the test machine has
# SMEP and SMAP and that the kernel turned both on.  A stray access
# elsewhere is reported in the serial log and let through for now; the
# runner prints each one at the end of the job.
DOC = ('`smap` (the kernel turned SMEP and SMAP on, and a program\'s system calls still copy its memory '
       'in and out)')
TESTS = [
    Test('smap', 'umiptest', [r'umiptest: \d+ passed, 0 failed'],
         boot_expect=[r'\[PAGING\] SMEP enabled', r'\[PAGING\] SMAP enabled']),
]
